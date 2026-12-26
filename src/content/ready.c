// What the game reads from its packages while it loads, kept ready in one file.
//
// On its way to the town the game opens some 470 packages (GROUP/NAME/1, zips) one by one: finds the end of the zip,
// reads its list of files, then two or three small files from it. Each package costs a look-up of its path (5 to 10 ms
// on a big card) and a handful of reads in different places. It is the same every time. So the first time everything
// it reads is remembered, and written to <data>/app/ready.bin once the town is open. The next starts read that one
// file, in one go, while the game's libraries load.
//
// Another town may need other files: what is not in here comes from the card, and is added when it is much. The file
// belongs to one set of packages (the number in its head); with another it is made anew.
//
// The lists of files in the packages are packed in here (pack.h): 20 MB of them on the way to a town, up to 300 KB each. (Up to 0.2.9 those
// of more than 64 KB were left out: 85 packages, 5 seconds.) The rest is packed already.
#include "ready.h"
#include "in_order.h"
#include "pack.h"
#include "../android/readfile.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
    PACKAGES = 4096,
    MOST = 28 << 20,                             // bytes kept; the heap has some 80 MB to spare while the game loads
    MOVE = 10 << 20,                             // a file of that much goes to the graphics' spare memory
    PIECE = 1 << 20,                             // bigger ones are not kept
    LIST = 2 << 10,                              // a list of files of that much is packed
    BLOCK = 1 << 20,
    WORTH_IT = 256 << 10,                        // this much new: the file is written again
    AFTER_MS = 8000,                             // that long after the town opened: its first pictures count too
};
#define MAGIC "TSTOrdy2"
#define LIST_BEGINS "PK\1\2"                      // the list of files in a zip

typedef struct { uint32_t at, size, packed; const uint8_t *data; } Piece;    // packed: how much it takes here, 0: it isn't packed
typedef struct { Piece *p; int n, room; } Pieces;                            // of one package, by place
typedef struct { char magic[8]; uint32_t content, pieces, data_size, crc; } Head;
typedef struct { uint32_t package, at, size, packed; } FilePiece;
static inline uint32_t room_of(uint32_t size, uint32_t packed) { return packed ? packed : size; }

static enum { OFF, READING, ON } g_state;
static uint32_t g_content;
static Pieces g_of[PACKAGES];
static uint8_t *g_blocks[MOST / BLOCK + 8];      // [0]: what the file held; the others: what was added
static int g_nblocks;
static size_t g_block_used, g_total, g_added;
static struct { const uint8_t *packed; uint8_t *plain; } g_opened;           // the packed piece that was asked for last
static bool g_dropped, g_had_file, g_full;        // full: there was something that had no room any more, though the file was there
static void *g_for_writing;                      // kept free for save(), which may have to work when no memory is left
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_read = PTHREAD_COND_INITIALIZER;

static void ready_path(char *out, size_t n) { snprintf(out, n, "%s/app/ready.bin", plat_data_dir()); }

// What comes on top while the game loads, and a big file, is in the graphics' spare memory (android/spare.h): the heap is at its fullest then
static uint8_t *take_block(size_t n) { uint8_t *p = spare_take(n, 64); return p ? p : malloc(n); }
static void give_block(uint8_t *p) { if (p && spare_size(p)) spare_give(p); else free(p); }

static void forget(void) {                       // with the lock
    free(g_opened.plain);
    g_opened.plain = NULL;
    g_opened.packed = NULL;
    for (int i = 0; i < PACKAGES; i++) { free(g_of[i].p); g_of[i] = (Pieces){0}; }
    for (int i = 0; i < g_nblocks; i++) give_block(g_blocks[i]);
    g_nblocks = 0;
    g_block_used = g_total = g_added = 0;
}

// Where in a package's pieces is the last one that starts at or before `at`? -1: none
static int before(const Pieces *k, uint32_t at) {
    int lo = 0, hi = k->n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (k->p[mid].at <= at) lo = mid + 1; else hi = mid;
    }
    return lo - 1;
}

static bool insert(int package, int where, Piece piece) {
    Pieces *k = &g_of[package];
    if (k->n == k->room) {
        int room = k->room ? k->room * 2 : 8;
        Piece *more = realloc(k->p, (size_t)room * sizeof *more);
        if (!more) return false;
        k->p = more;
        k->room = room;
    }
    memmove(&k->p[where + 1], &k->p[where], (size_t)(k->n - where) * sizeof *k->p);
    k->p[where] = piece;
    k->n++;
    return true;
}

// ---- reading the file ----------------------------------------------------------------------------------------------
static bool read_whole(int h, void *to, size_t n) {
    for (size_t got = 0; got < n;) {
        size_t piece = n - got < 1 << 20 ? n - got : 1 << 20;
        int k = plat_read(h, (char *)to + got, piece);
        if (k <= 0) return false;
        got += (size_t)k;
    }
    return true;
}

static bool load(void) {
    char path[300];
    ready_path(path, sizeof path);
    int h = plat_open(path, false);
    if (h < 0) return false;
    int64_t size = plat_size(h);
    Head head;
    FilePiece *list = NULL;
    uint8_t *data = NULL;
    bool ok = read_whole(h, &head, sizeof head) && !memcmp(head.magic, MAGIC, 8) && head.content == g_content && head.data_size <= MOST + BLOCK &&
              head.pieces < 1000000 && size == (int64_t)(sizeof head + head.pieces * sizeof *list + head.data_size);
    if (ok) {
        list = malloc(head.pieces * sizeof *list + 1);
        data = malloc(head.data_size + 1);
        ok = list && data && read_whole(h, list, head.pieces * sizeof *list) && read_whole(h, data, head.data_size) &&
             (uint32_t)crc32(crc32(0, (const Bytef *)list, head.pieces * sizeof *list), data, head.data_size) == head.crc;
    }
    plat_close(h);
    size_t at = 0;
    for (uint32_t i = 0; ok && i < head.pieces; i++) {
        uint32_t room = room_of(list[i].size, list[i].packed);
        ok = list[i].package < PACKAGES && list[i].size <= PIECE + BLOCK && room <= head.data_size - at &&
             insert((int)list[i].package, g_of[list[i].package].n, (Piece){ list[i].at, list[i].size, list[i].packed, data + at });
        at += room;
    }
    free(list);
    if (ok) { g_blocks[g_nblocks++] = data; g_block_used = BLOCK; g_total = head.data_size; g_had_file = true; g_full = g_total + (64 << 10) > MOST; }
    else { free(data); forget(); }
    return ok;
}

static void *reader(void *u) {
    (void)u;
    uint64_t t0 = plat_ms();
    bool ok = load();                            // (nobody else touches anything until the state says ON)
    pthread_mutex_lock(&g_lock);
    g_state = ON;
    pthread_cond_broadcast(&g_read);
    pthread_mutex_unlock(&g_lock);
    if (ok) LOGI("ready", "what the last loading read is ready: %u KB in %u ms", (unsigned)(g_total >> 10), (unsigned)(plat_ms() - t0));
    else LOGI("ready", "this is the first loading with this content: what it reads is kept for the next time");
    return NULL;
}

static bool run_beside(void *(*fn)(void *)) {
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    int r = pthread_create(&t, &a, fn, NULL);
    pthread_attr_destroy(&a);
    return r == 0;
}

void ready_start(uint32_t content) {
    spare_when_empty(ready_give_way);
    if (!g_for_writing) g_for_writing = malloc(1 << 20);
    g_content = content;
    g_dropped = false;
    g_state = READING;
    if (!run_beside(reader)) reader(NULL);
}

// ---- while the game loads ----------------------------------------------------------------------------------------------
static bool on(void) {                           // with the lock; waits for the file
    while (g_state == READING) pthread_cond_wait(&g_read, &g_lock);
    return g_state == ON;
}

// What a packed piece says, from `off` on
static bool from_packed(const Piece *p, uint32_t off, void *dst, size_t n) { // with the lock
    if (!off && n == p->size) return pack_open(dst, n, p->data, p->packed);
    if (g_opened.packed != p->data) {
        free(g_opened.plain);
        g_opened.packed = NULL;
        g_opened.plain = malloc(p->size);
        if (!g_opened.plain || !pack_open(g_opened.plain, p->size, p->data, p->packed)) return false;
        g_opened.packed = p->data;
    }
    memcpy(dst, g_opened.plain + off, n);
    return true;
}

bool ready_get(int package, uint32_t at, void *dst, size_t n) {
    if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == OFF || package >= PACKAGES) return false;
    pthread_mutex_lock(&g_lock);
    const Pieces *k = &g_of[package];
    size_t done = 0;
    if (on()) {
        while (done < n) {                       // out of one piece, or out of several that follow each other
            uint32_t from = at + (uint32_t)done;
            const Piece *p = NULL;
            for (int i = before(k, from), tries = 0; i >= 0 && tries < 4 && !p; i--, tries++)       // (they may overlap)
                if (from - k->p[i].at < k->p[i].size) p = &k->p[i];
            if (!p) break;
            size_t some = p->size - (from - p->at);
            if (some > n - done) some = n - done;
            if (!p->packed) memcpy((uint8_t *)dst + done, p->data + (from - p->at), some);
            else if (!from_packed(p, from - p->at, (uint8_t *)dst + done, some)) break;
            done += some;
        }
    }
    bool found = done == n;
    pthread_mutex_unlock(&g_lock);
    return found;
}

void ready_add(int package, uint32_t at, const void *data, size_t n) {
    if (__atomic_load_n(&g_state, __ATOMIC_ACQUIRE) == OFF || package >= PACKAGES || n > PIECE) return;
    uint8_t *packed = NULL;
    size_t size = 0;
    if (n >= LIST && !memcmp(data, LIST_BEGINS, 4) && (packed = malloc(n))) size = pack(packed, n, data, n);
    const uint8_t *from = size ? packed : data;
    size_t room = size ? size : n;
    pthread_mutex_lock(&g_lock);
    if (on() && g_total + room <= MOST) {
        Pieces *k = &g_of[package];
        int i = before(k, at);
        uint8_t *block = g_nblocks ? g_blocks[g_nblocks - 1] : NULL;
        bool fits = block && g_block_used + room <= BLOCK;
        Piece *last = i >= 0 ? &k->p[i] : NULL;
        if (fits && !size && last && !last->packed && last->at + last->size == at && last->data + last->size == block + g_block_used) {
            memcpy(block + g_block_used, from, room);                       // goes on where the last one ended
            last->size += (uint32_t)n;
        } else {
            if (!fits && (block = g_nblocks < (int)(sizeof g_blocks / sizeof *g_blocks) ? take_block(BLOCK) : NULL)) { g_blocks[g_nblocks++] = block; g_block_used = 0; }
            if (!block || !insert(package, i + 1, (Piece){ at, (uint32_t)n, (uint32_t)size, block + g_block_used })) room = 0;
            else memcpy(block + g_block_used, from, room);
        }
        g_block_used += room;
        g_total += room;
        g_added += room;
    } else if (g_state == ON && g_had_file) g_full = true;
    pthread_mutex_unlock(&g_lock);
    free(packed);
}
bool ready_is_full(void) { return g_full; }

// The graphics run now, and have memory to spare
void ready_make_room(void) {
    pthread_mutex_lock(&g_lock);
    const uint8_t *was = on() && g_nblocks && g_total > MOVE ? g_blocks[0] : NULL;
    uint8_t *to = was ? spare_take(g_total + 1, 64) : NULL;                  // (nothing was added yet: this is all)
    if (to && g_nblocks == 1 && !g_added) {
        memcpy(to, was, g_total);
        for (int i = 0; i < PACKAGES; i++) for (int j = 0; j < g_of[i].n; j++) g_of[i].p[j].data = to + (g_of[i].p[j].data - was);
        free(g_blocks[0]);
        g_blocks[0] = to;
        LOGI("ready", "%u KB of it are in the graphics' spare memory", (unsigned)(g_total >> 10));
    } else if (to) spare_give(to);
    pthread_mutex_unlock(&g_lock);
}

void ready_drop(void) {
    pthread_mutex_lock(&g_lock);
    bool first = !g_dropped;
    g_dropped = true;
    if (on()) { g_state = OFF; forget(); }
    pthread_mutex_unlock(&g_lock);
    if (!first) return;
    char path[300];
    ready_path(path, sizeof path);
    remove(path);
}

// ---- writing the file ------------------------------------------------------------------------------------------------------
static bool write_whole(int h, const void *from, size_t n) {
    for (size_t done = 0; done < n;) {
        size_t piece = n - done < 256 * 1024 ? n - done : 256 * 1024;
        if (plat_write(h, (const char *)from + done, piece) != (int)piece) return false;
        done += piece;
    }
    return true;
}

static void save(void) {                         // (the state is OFF: nobody else is in here any more)
    free(g_for_writing);
    g_for_writing = NULL;
    enum { CARD_MB = 100 };                      // so much stays free on the memory card: the town's saves need room
    uint64_t total, left;
    if (plat_disk_space(plat_data_dir(), &total, &left) && left < ((uint64_t)CARD_MB << 20) + g_total) { LOGW("ready", "the memory card is nearly full: nothing is kept for the next loading"); return; }
    char path[300], tmp[310];
    ready_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    Head head = { .content = g_content };
    memcpy(head.magic, MAGIC, 8);
    for (int i = 0; i < PACKAGES; i++) head.pieces += (uint32_t)g_of[i].n;
    FilePiece *list = malloc(head.pieces * sizeof *list + 1);
    int h = list ? plat_open(tmp, true) : -1;
    if (h < 0) { free(list); LOGW("ready", "cannot write %s", tmp); return; }
    uint32_t n = 0;
    for (int i = 0; i < PACKAGES; i++)
        for (int j = 0; j < g_of[i].n; j++) {
            const Piece *p = &g_of[i].p[j];
            list[n++] = (FilePiece){ (uint32_t)i, p->at, p->size, p->packed };
            head.data_size += room_of(p->size, p->packed);
        }
    uLong crc = crc32(0, (const Bytef *)list, n * sizeof *list);
    // In pieces of 256 KB: the small ones one by one would take the card minutes
    uint8_t *buf = malloc(256 * 1024);
    size_t in = 0;
    bool ok = buf && write_whole(h, &head, sizeof head) && write_whole(h, list, n * sizeof *list);
    for (int i = 0; ok && i < PACKAGES; i++)
        for (int j = 0; ok && j < g_of[i].n; j++) {
            const Piece *p = &g_of[i].p[j];
            uint32_t room = room_of(p->size, p->packed);
            crc = crc32(crc, p->data, room);
            for (uint32_t off = 0; ok && off < room;) {
                size_t k = room - off < 256 * 1024 - in ? room - off : 256 * 1024 - in;
                memcpy(buf + in, p->data + off, k);
                in += k;
                off += (uint32_t)k;
                if (in == 256 * 1024) { ok = write_whole(h, buf, in); in = 0; }
            }
        }
    ok = ok && write_whole(h, buf, in);
    head.crc = (uint32_t)crc;
    ok = ok && plat_seek(h, 0) && write_whole(h, &head, sizeof head);
    plat_close(h);
    free(buf);
    free(list);
    remove(path);
    if (g_dropped) { remove(tmp); return; }
    if (!ok || rename(tmp, path) != 0) { LOGW("ready", "cannot write %s (memory card full?)", path); remove(tmp); return; }
    LOGI("ready", "what this loading read is kept for the next one: %u KB in %u pieces", (unsigned)(head.data_size >> 10), (unsigned)n);
}

static void *finish(void *u) {
    (void)u;
    plat_thread_is(THREAD_HELPS);
    plat_sleep_ms(AFTER_MS);
    pthread_mutex_lock(&g_lock);
    bool mine = on();
    __atomic_store_n(&g_state, OFF, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_lock);
    if (!mine) return NULL;
    in_order_end();
    if (g_added > WORTH_IT) save();
    pthread_mutex_lock(&g_lock);
    forget();
    free(g_for_writing);
    g_for_writing = NULL;
    pthread_mutex_unlock(&g_lock);
    return NULL;
}

// The heap and the graphics are both full (spare.h). In a very big town that is when it opens, right before its first save, and a first loading has
// all its 28 MB here then. It is written first, or else the next start would be a first one again, and end in the same place.
bool ready_give_way(void) {
    pthread_mutex_lock(&g_lock);
    const bool mine = g_state == ON && g_total;
    if (mine) {
        __atomic_store_n(&g_state, OFF, __ATOMIC_RELEASE);
        free(g_opened.plain);                    // (a little to write with)
        g_opened.plain = NULL;
        g_opened.packed = NULL;
    }
    pthread_mutex_unlock(&g_lock);
    if (!mine) return false;
    const uint64_t t0 = plat_ms();
    const unsigned kb = (unsigned)(g_total >> 10);
    in_order_end();
    if (g_added > WORTH_IT) save();
    pthread_mutex_lock(&g_lock);
    forget();
    free(g_for_writing);
    g_for_writing = NULL;
    pthread_mutex_unlock(&g_lock);
    LOGI("ready", "no memory was left: %u KB of ours given back in %u ms", kb, (unsigned)(plat_ms() - t0));
    return true;
}

void ready_loaded(void) {
    static bool done;
    rf_in_play();
    if (done || g_state == OFF) return;
    done = true;
    run_beside(finish);
}
