// How everybody moves, kept in memory.
//
// For each way that somebody can walk, stand or work there is a small file (.bcell, some 200 bytes packed): which pictures, and how long each. The game reads it when
// he does so for the first time. In another part of a big town that is a hundred people at once, 3 to 5 ms for each on the card, and all in the frame.
//
// All of them together are less than 1 MB. So they are kept in one file, <data>/app/moves.bin, which is read when the town is open. The first time
// it is made by a thread, in half a minute, while the game goes on. It belongs to one set of packages (the number in its head); with another it is made anew.
#include "moves.h"
#include "../android/bionic.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define MAGIC "TSTOmov1"
#define ENDS_WITH ".bcell"
enum { MOST = 65536, MOST_BYTES = 8 << 20, END = 22, NAMES = 46, LOCAL = 30, SPARE = 64, PAUSE_MS = 4, STACK = 64 << 10 };          // END, NAMES, LOCAL: the sizes of a zip's three kinds of heads
typedef struct { uint32_t package, at, size, data; } Piece;                  // of a package's file, as it is there; data: where it is in ours
typedef struct { char magic[8]; uint32_t content, pieces, size, crc; } Head;

static Piece *g_piece;                           // by package and place
static uint32_t g_pieces;
static uint8_t *g_data;
static bool g_ready, g_dropped;
static struct { uint32_t content; int packages; MovesPackage which; } g_start;

static uint32_t at32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t at16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint8_t *take(size_t n) { uint8_t *p = spare_take(n, 64); return p ? p : heap_take(n); }
static void give(uint8_t *p) { if (p && spare_size(p)) spare_give(p); else heap_give(p); }

bool moves_get(int package, uint32_t at, void *to, size_t n) {
    if (!__atomic_load_n(&g_ready, __ATOMIC_ACQUIRE)) return false;
    uint32_t lo = 0, hi = g_pieces;
    while (lo < hi) {
        const uint32_t mid = (lo + hi) / 2;
        const Piece *p = &g_piece[mid];
        if (p->package < (uint32_t)package || (p->package == (uint32_t)package && p->at <= at)) lo = mid + 1; else hi = mid;
    }
    const Piece *p = lo ? &g_piece[lo - 1] : NULL;
    if (!p || p->package != (uint32_t)package || at - p->at >= p->size || n > p->size - (at - p->at)) return false;
    memcpy(to, g_data + p->data + (at - p->at), n);
    return true;
}

static void file_path(char *path, size_t n) { snprintf(path, n, "%s/app/moves.bin", plat_data_dir()); }
static bool do_all(int h, void *data, size_t n, bool write) {
    for (size_t done = 0; done < n; ) {
        const size_t some = n - done < 256 << 10 ? n - done : 256 << 10;
        const int k = write ? plat_write(h, (char *)data + done, some) : plat_read(h, (char *)data + done, some);
        if (k <= 0) return false;
        done += (size_t)k;
    }
    return true;
}
static uint32_t crc_of(const Piece *piece, uint32_t pieces, const uint8_t *data, uint32_t size) {
    return (uint32_t)crc32(crc32(0, (const Bytef *)piece, (uInt)(pieces * sizeof *piece)), data, size);
}

static bool load(void) {
    char path[300];
    file_path(path, sizeof path);
    const int h = plat_open(path, false);
    if (h < 0) return false;
    Head head;
    Piece *piece = NULL;
    uint8_t *data = NULL;
    bool ok = do_all(h, &head, sizeof head, false) && !memcmp(head.magic, MAGIC, sizeof head.magic) && head.content == g_start.content && head.pieces <= MOST && head.size <= MOST_BYTES &&
              (piece = heap_take(head.pieces * sizeof *piece + 1)) && (data = take(head.size + 1)) && do_all(h, piece, head.pieces * sizeof *piece, false) && do_all(h, data, head.size, false) &&
              crc_of(piece, head.pieces, data, head.size) == head.crc;
    plat_close(h);
    for (uint32_t i = 0; ok && i < head.pieces; i++) ok = piece[i].data <= head.size && piece[i].size <= head.size - piece[i].data;
    if (!ok) { heap_give(piece); give(data); return false; }
    g_piece = piece;
    g_pieces = head.pieces;
    g_data = data;
    return true;
}
static void save(uint32_t size) {
    char path[300], tmp[310];
    file_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    Head head = { .content = g_start.content, .pieces = g_pieces, .size = size, .crc = crc_of(g_piece, g_pieces, g_data, size) };
    memcpy(head.magic, MAGIC, sizeof head.magic);
    const int h = plat_open(tmp, true);
    const bool ok = h >= 0 && do_all(h, &head, sizeof head, true) && do_all(h, g_piece, g_pieces * sizeof *g_piece, true) && do_all(h, g_data, size, true);
    if (h >= 0) plat_close(h);
    remove(path);
    if (!ok || rename(tmp, path)) { LOGW("moves", "cannot write %s (memory card full?)", path); remove(tmp); }
}

static int by_place(const void *a, const void *b) {
    const Piece *x = a, *y = b;
    return x->package != y->package ? (x->package < y->package ? -1 : 1) : x->at != y->at ? (x->at < y->at ? -1 : 1) : 0;
}
// Those in one package, from its list of names. Their sizes are a little too big for now: how long the head before the data is stands in that head
static void look_into(int package, const RfPackage *p, uint32_t *room) {
    uint8_t end[END];
    if (p->size < END || !rf_read_package(p, p->size - END, end, END, false) || memcmp(end, "PK\5\6", 4)) return;
    const uint32_t size = at32(end + 12), from = at32(end + 16);
    uint8_t *list = size <= p->size && from <= p->size - size ? heap_take(size + 1) : NULL;
    if (!list) return;
    const size_t tail = strlen(ENDS_WITH);
    if (rf_read_package(p, from, list, size, false))
        for (uint32_t at = 0; at + NAMES <= size && !memcmp(list + at, "PK\1\2", 4); ) {
            const uint32_t name = at16(list + at + 28), extra = at16(list + at + 30), note = at16(list + at + 32), packed = at32(list + at + 20);
            if (at + NAMES + name > size) break;
            if (name > tail && !memcmp(list + at + NAMES + name - tail, ENDS_WITH, tail) && packed < 64 << 10 && g_pieces < MOST) {
                if (g_pieces == *room) {
                    Piece *more = realloc(g_piece, (*room = *room ? *room * 2 : 512) * sizeof *more);
                    if (!more) { *room = g_pieces; break; }
                    g_piece = more;
                }
                g_piece[g_pieces++] = (Piece){ (uint32_t)package, at32(list + at + 42), LOCAL + name + extra + SPARE + packed, packed };
            }
            at += NAMES + name + extra + note;
        }
    heap_give(list);
}
static bool make(void) {
    uint32_t room = 0, most = 0, used = 0, kept = 0;
    g_pieces = 0;
    for (int i = 0; i < g_start.packages && !g_dropped; i++) {
        RfPackage p;
        if (!g_start.which(i, &p)) continue;
        look_into(i, &p, &room);
        plat_sleep_ms(PAUSE_MS);
    }
    for (uint32_t i = 0; i < g_pieces; i++) most += g_piece[i].size;
    if (g_dropped || !g_pieces || most > MOST_BYTES || !(g_data = take(most))) return false;
    qsort(g_piece, g_pieces, sizeof *g_piece, by_place);
    for (uint32_t i = 0; i < g_pieces && !g_dropped; i++) {
        Piece one = g_piece[i];
        RfPackage p;
        uint8_t *to = g_data + used;
        if (!g_start.which((int)one.package, &p) || one.at >= p.size) continue;
        if (one.size > p.size - one.at) one.size = p.size - one.at;
        if (one.size < LOCAL || !rf_read_package(&p, one.at, to, one.size, false) || memcmp(to, "PK\3\4", 4)) continue;
        const uint32_t whole = LOCAL + at16(to + 26) + at16(to + 28) + one.data;                             // (`data` is its packed size until here)
        if (whole > one.size) continue;
        g_piece[kept++] = (Piece){ one.package, one.at, whole, used };
        used += whole;
        plat_sleep_ms(PAUSE_MS);
    }
    g_pieces = kept;
    if (g_dropped || !kept) return false;
    save(used);
    return true;
}
static void *work(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HELPS);
    const uint64_t from = plat_ms();
    const bool had = load(), ok = had || make();
    if (ok && !g_dropped) {
        __atomic_store_n(&g_ready, true, __ATOMIC_RELEASE);
        LOGI("moves", "how everybody moves is in memory: %u small files, %s in %u ms", (unsigned)g_pieces, had ? "read" : "collected for the next starts as well,", (unsigned)(plat_ms() - from));
    } else LOGW("moves", "how everybody moves comes from the card, one by one");
    return NULL;
}

void moves_drop(void) {                          // (its memory stays: somebody may be reading)
    char path[300];
    if (g_dropped || !g_start.which) return;
    g_dropped = true;
    __atomic_store_n(&g_ready, false, __ATOMIC_RELEASE);
    file_path(path, sizeof path);
    remove(path);
}
void moves_start(uint32_t content, int packages, MovesPackage which) {
    if (g_start.which) return;
    g_start.content = content;
    g_start.packages = packages;
    g_start.which = which;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, work, NULL)) LOGW("moves", "no thread for it");
    pthread_attr_destroy(&a);
}
