// What a loading reads from the packages one after the other, kept in that order in one file, and read ahead from there in the next one.
//
// ready.c keeps what a loading reads in memory, up to 28 MB: there is no room for more. The biggest towns read half as much again, in some 1,400 pieces from 360 packages, and a
// Vita waits 8 of the last 40 seconds for them, doing nothing else. They are nearly the same ones in the same order each time. So those that didn't fit in there go to
// <data>/app/in-order.bin, in the order they were wanted, while the second loading reads them. In all others a thread reads that file from its beginning, up to 4 MB before the game:
// one file in one go is four times as fast as small pieces from everywhere, and the game works on what it has in the meantime.
// (Only a list of what to read ahead, from the packages themselves, brought nothing: the thread was as slow as the game, and the game waited for the thread.)
//
// The order is a guess: another town, a new season, and the game asks for something else. What isn't here comes from its package as ever. What was asked for further down in
// the file shows where the game is by now, and the thread goes on from there. When the guess was a bad one the file goes, and the next loading makes it anew.
//
// The way home from the friends' map loads the whole town once more, and nothing of ready.c is left by then: up to 0.4.7 all 45 MB came piece by piece again, and it took longer than
// the start. It has a file of its own in the same way, with everything in it (<data>/app/way-home.bin), from the second time on.
#include "in_order.h"
#include "../android/spare.h"
#include "ready.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

enum {
    MOST = 12000, MOST_DATA = 64 << 20,          // pieces, and how much they may be together
    BIGGEST = 512 << 10,                         // bigger ones are not kept
    ROOM = 4 << 20,                              // so much is in memory at a time
    AT_ONCE = 256 << 10,                         // read, or written, in one go
    LEFT_BEHIND = 64,                            // so many before the last one that was asked for may still be wanted, as long as there is room
    CARD_MB = 300,                               // so much stays free on the memory card: the town's saves need room
    A_STEP = 16,                                 // two in a row that are no further apart than that show where the game is
    STACK = 32 << 10,
};
#define MAGIC "TSTOord2"
typedef struct { uint32_t package, at, size, asked, crc; } Kept;             // asked: more than size at the end of a package. The file: Head, the data of one after the other, then what they are
typedef struct { char magic[8]; uint32_t content, n, data_size, crc; } Head;

static uint32_t g_content;
static bool g_home;                              // which of the two
static unsigned g_times;                         // how many loadings there were
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_news = PTHREAD_COND_INITIALIZER, g_room = PTHREAD_COND_INITIALIZER;

static void path_of(char *out, size_t n, const char *end) { snprintf(out, n, "%s/app/%s.bin%s", plat_data_dir(), g_home ? "way-home" : "in-order", end); }
static bool read_all(int h, void *to, size_t n, int64_t from) {
    for (size_t got = 0; got < n;) {
        const int k = plat_read_at(h, (char *)to + got, n - got, from + (int64_t)got);
        if (k <= 0) return false;
        got += (size_t)k;
    }
    return true;
}

// ---- the next time: the thread that reads ahead ---------------------------------------------------------------------------------------
static enum { OFF, WAITS, RUNS, ENDS } g_state;  // WAITS: for the first one to be asked for
static struct { Kept *k; uint32_t *from; uint8_t **data; int n, h; } g_list;                     // from: in the file; data: read, and not asked for yet
static int g_first, g_next, g_reading, g_asked, g_far;                       // data is between g_first and g_next, on its way up to g_reading; the last one asked for; one that was asked for further on
static size_t g_held;
static unsigned g_found, g_direct, g_missed, g_damaged;      // direct: in the file, but not in memory: read from it there and then
static uint64_t g_waited_us;

static void let_go(int i) {                      // with the lock, all of these
    if (!g_list.data[i]) return;
    free(g_list.data[i]);
    g_list.data[i] = NULL;
    g_held -= g_list.k[i].size;
    pthread_cond_signal(&g_room);
}
static void forget(void) {
    for (int i = g_first; i < g_next; i++) let_go(i);
    if (g_list.k) plat_close(g_list.h);
    free(g_list.k);
    free(g_list.data);
    free(g_list.from);
    memset(&g_list, 0, sizeof g_list);
    g_first = g_next = g_reading = g_asked = g_far = 0;
}
static bool load(void) {
    char path[300];
    path_of(path, sizeof path, "");
    const int h = plat_open(path, false);
    if (h < 0) return false;
    Head head;
    if (!read_all(h, &head, sizeof head, 0) || memcmp(head.magic, MAGIC, 8) || head.content != g_content || !head.n || head.n > MOST) { plat_close(h); return false; }
    const size_t size = head.n * sizeof *g_list.k;
    g_list.k = malloc(size);
    g_list.data = calloc(head.n, sizeof *g_list.data);
    g_list.from = malloc(head.n * sizeof *g_list.from);
    g_list.n = (int)head.n;
    g_list.h = h;
    if (!g_list.k) plat_close(h);
    bool ok = g_list.k && g_list.data && g_list.from && read_all(h, g_list.k, size, (int64_t)sizeof head + head.data_size) &&
              (uint32_t)crc32(0, (const Bytef *)g_list.k, (uInt)size) == head.crc;
    uint32_t from = sizeof head;
    for (int i = 0; ok && i < g_list.n; from += g_list.k[i++].size) { g_list.from[i] = from; ok = g_list.k[i].size && g_list.k[i].size <= BIGGEST; }
    if (!ok || from != sizeof head + head.data_size) { forget(); return false; }
    return true;
}

static void *reader(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HAND);                 // (it mostly waits for the card, and somebody may wait for it)
    uint8_t *buffer = malloc(BIGGEST);
    pthread_mutex_lock(&g_lock);
    while (buffer && g_state == RUNS && g_next < g_list.n) {
        const uint32_t wants = g_list.k[g_next].size;
        for (; g_first < g_next && (!g_list.data[g_first] || (g_first < g_asked && g_held + AT_ONCE + wants > ROOM)); g_first++) let_go(g_first);
        if (g_held + AT_ONCE + wants > ROOM) { pthread_cond_wait(&g_room, &g_lock); continue; }
        const int begin = g_next;
        int end = begin + 1;
        uint32_t size = wants;
        while (end < g_list.n && size + g_list.k[end].size <= AT_ONCE) size += g_list.k[end++].size;
        g_reading = end;
        pthread_mutex_unlock(&g_lock);
        const bool ok = read_all(g_list.h, buffer, size, g_list.from[begin]);
        pthread_mutex_lock(&g_lock);
        for (int i = begin; ok && i < end; i++) {
            uint8_t *data = i >= g_asked - LEFT_BEHIND ? malloc(g_list.k[i].size) : NULL;
            if (!data) continue;                 // (then it comes from its package)
            memcpy(data, buffer + (g_list.from[i] - g_list.from[begin]), g_list.k[i].size);
            if ((uint32_t)crc32(0, data, g_list.k[i].size) != g_list.k[i].crc) { free(data); g_damaged++; continue; }
            g_list.data[i] = data;
            g_held += g_list.k[i].size;
        }
        if (g_next < end) g_next = end;
        g_reading = g_next;
        pthread_cond_broadcast(&g_news);
        if (!ok) break;
    }
    g_state = OFF;
    pthread_cond_broadcast(&g_news);
    pthread_mutex_unlock(&g_lock);
    free(buffer);
    return NULL;
}
static bool begin(void) {
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    g_state = RUNS;
    if (pthread_create(&t, &a, reader, NULL)) g_state = OFF;
    pthread_attr_destroy(&a);
    return g_state == RUNS;
}

static bool holds(int i, uint32_t package, uint32_t at, size_t n) {
    const Kept *k = &g_list.k[i];
    return k->package == package && at >= k->at && at - k->at < k->size && (n <= k->size - (at - k->at) || (at == k->at && n == k->asked));
}
// Where it is: read already, or on its way, or further down in the file; else one that is in the file only (passed over, or given out before). -1: nowhere
static int find(uint32_t package, uint32_t at, size_t n) {
    for (int i = g_first; i < g_list.n; i++) if ((i >= g_next || g_list.data[i]) && holds(i, package, at, n)) return i;
    for (int i = 0; i < g_next; i++) if (holds(i, package, at, n)) return i;
    return -1;
}
static size_t part_of(const Kept *k, uint32_t at, size_t n) { return n < k->size - (at - k->at) ? n : k->size - (at - k->at); }
// The order was another one: from the file, without opening its package. (With the lock: the file stays open.)
static size_t from_file(int i, uint32_t at, void *to, size_t n) {
    const Kept *k = &g_list.k[i];
    uint8_t *data = malloc(k->size);
    size_t got = 0;
    if (data && read_all(g_list.h, data, k->size, g_list.from[i])) {
        if ((uint32_t)crc32(0, data, k->size) == k->crc) { got = part_of(k, at, n); memcpy(to, data + (at - k->at), got); }
        else g_damaged++;
    }
    free(data);
    return got;
}
// The thread has only just begun, and reads this one next
static bool comes_next(int i) { return g_state == RUNS && i < g_next + A_STEP && g_held < ROOM / 2; }
size_t in_order_get(int package, uint32_t at, void *to, size_t n) {
    if (!__atomic_load_n(&g_list.k, __ATOMIC_ACQUIRE) || !n || n > BIGGEST) return 0;
    size_t got = 0;
    pthread_mutex_lock(&g_lock);
    if (g_list.k) {
        int i = find((uint32_t)package, at, n), far = 0;
        if (i >= 0 && g_state == WAITS) begin();   // from the beginning, whatever was asked for first: one that lies far down says nothing about where the game is
        const uint64_t t0 = plat_us();
        while (i >= g_next && (i < g_reading || comes_next(i))) { pthread_cond_wait(&g_news, &g_lock); if (!g_list.k) i = -1; }
        g_waited_us += plat_us() - t0;
        if (i >= 0 && i < g_next && g_list.data[i]) {
            const Kept *k = &g_list.k[i];
            got = part_of(k, at, n);
            memcpy(to, g_list.data[i] + (at - k->at), got);
            if (at + got == k->at + k->size) let_go(i);
            g_found++;
        } else if (i >= 0) {
            if ((got = from_file(i, at, to, n))) g_direct++;
            if (i >= g_next) {                     // is the game further than we are? Two in a row say so (one alone may be a piece that is wanted several times)
                far = i;
                if (g_far && i > g_far && i - g_far <= A_STEP) g_next = i + 1;
                else i = -1;
            }
        }
        if (i > g_asked && i < g_next) { g_asked = i; pthread_cond_signal(&g_room); }
        if (!got) g_missed++;
        g_far = far;                             // (0 again after one that was where it should be: two in a row)
    }
    pthread_mutex_unlock(&g_lock);
    return got;
}

// ---- the first time: writing the file -----------------------------------------------------------------------------------------------
static struct { int h; Kept *k; int n; uint32_t size; uint8_t *buffer; size_t in; } g_new;
static bool write_out(void) {
    const bool ok = plat_write(g_new.h, g_new.buffer, g_new.in) == (int)g_new.in;
    g_new.in = 0;
    return ok;
}
static void give_up(void) {                      // with the lock
    char path[310];
    if (!g_new.k) return;
    plat_close(g_new.h);
    free(g_new.k);
    free(g_new.buffer);
    memset(&g_new, 0, sizeof g_new);
    path_of(path, sizeof path, ".new");
    remove(path);
}
static void begin_new(void) {
    char path[310];
    uint64_t total, left;
    if (plat_disk_space(plat_data_dir(), &total, &left) && left < (uint64_t)CARD_MB << 20) return;
    path_of(path, sizeof path, ".new");
    const int h = plat_open(path, true);
    if (h < 0) return;
    g_new.h = h;
    g_new.k = malloc(MOST * sizeof *g_new.k);
    g_new.buffer = malloc(AT_ONCE);
    if (!g_new.k) { plat_close(h); remove(path); return; }
    memset(g_new.buffer, 0, g_new.buffer ? sizeof(Head) : 0);                // (the head comes last)
    g_new.in = sizeof(Head);
    if (!g_new.buffer) give_up();
}
void in_order_add(int package, uint32_t at, const void *data, size_t n, size_t asked) {
    if (!n || n > BIGGEST || !g_new.k || !(g_home || ready_is_full())) return;
    pthread_mutex_lock(&g_lock);
    if (g_new.k && g_new.n < MOST && g_new.size + n <= MOST_DATA) {
        bool ok = true;
        for (size_t done = 0; ok && done < n;) {
            const size_t some = n - done < AT_ONCE - g_new.in ? n - done : AT_ONCE - g_new.in;
            memcpy(g_new.buffer + g_new.in, (const uint8_t *)data + done, some);
            done += some;
            if ((g_new.in += some) == AT_ONCE) ok = write_out();
        }
        g_new.k[g_new.n++] = (Kept){ (uint32_t)package, at, (uint32_t)n, (uint32_t)asked, (uint32_t)crc32(0, data, (uInt)n) };
        g_new.size += (uint32_t)n;
        if (!ok) { LOGW("in-order", "no room for this on the memory card"); give_up(); }
    }
    pthread_mutex_unlock(&g_lock);
}
static void finish_new(void) {                   // with the lock
    enum { WORTH_IT = 32 };
    if (!g_new.k) return;
    if (g_new.n < WORTH_IT) { give_up(); return; }
    const size_t size = (size_t)g_new.n * sizeof *g_new.k;
    Head head = { .content = g_content, .n = (uint32_t)g_new.n, .data_size = g_new.size, .crc = (uint32_t)crc32(0, (const Bytef *)g_new.k, (uInt)size) };
    memcpy(head.magic, MAGIC, 8);
    if (!write_out() || plat_write(g_new.h, g_new.k, size) != (int)size || !plat_seek(g_new.h, 0) || plat_write(g_new.h, &head, sizeof head) != (int)sizeof head) { give_up(); return; }
    plat_close(g_new.h);
    char path[300], tmp[310];
    path_of(path, sizeof path, "");
    path_of(tmp, sizeof tmp, ".new");
    remove(path);
    if (rename(tmp, path)) remove(tmp);
    else LOGI("in-order", g_home ? "the way home: %d pieces, %u KB, are in one file for the next time" : "%d pieces that had no room in memory, %u KB, are in one file: the next loading reads them ahead", g_new.n, (unsigned)(g_new.size >> 10));
    free(g_new.k);
    free(g_new.buffer);
    memset(&g_new, 0, sizeof g_new);
}

// ---- when ------------------------------------------------------------------------------------------------------------------------
static bool g_drops;                              // the game changed a package: no more of this until the next start
static bool give_way(void) {                     // (asked by who found no memory)
    pthread_mutex_lock(&g_lock);
    const bool some = g_list.k || g_new.k;
    pthread_mutex_unlock(&g_lock);
    if (some) in_order_end();
    return some;
}
static void start(bool home) {
    pthread_mutex_lock(&g_lock);
    if (g_state == OFF && !g_list.k && !g_new.k && g_content && !g_drops) {
        g_home = home;
        g_times++;
        g_found = g_direct = g_missed = g_damaged = 0;
        g_waited_us = 0;
        if (load()) { g_state = WAITS; LOGI("in-order", home ? "the way home: %d pieces are read ahead" : "%d pieces that had no room in memory are read ahead", g_list.n); }
        else begin_new();
    }
    pthread_mutex_unlock(&g_lock);
}
void in_order_start(uint32_t content) {
    g_content = content;
    spare_when_empty(give_way);
    start(false);
}
void in_order_home(void) { start(true); }
bool in_order_way_home(void) { return g_home && (__atomic_load_n(&g_list.k, __ATOMIC_RELAXED) || __atomic_load_n(&g_new.k, __ATOMIC_RELAXED)); }
static void *finish(void *times) {
    enum { AFTER_MS = 8000 };                    // (what is on the screen first comes late, some of it)
    plat_sleep_ms(AFTER_MS);
    if (__atomic_load_n(&g_times, __ATOMIC_RELAXED) == (unsigned)(uintptr_t)times) in_order_end();
    return NULL;
}
void in_order_loaded(void) {
    static unsigned done;
    const unsigned times = __atomic_load_n(&g_times, __ATOMIC_RELAXED);
    if (done == times) return;
    done = times;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, finish, (void *)(uintptr_t)times)) in_order_end();
    pthread_attr_destroy(&a);
}
static bool stop(void) {                         // with the lock. Was the guess a good one?
    const bool had = g_list.k != NULL, good = g_missed * 3 < g_found + g_direct && !g_damaged;
    if (had) LOGI("in-order", "%u pieces had been read ahead, %u came from the file one by one, %u were not in it; the game waited %u ms for those that were on their way", g_found, g_direct, g_missed, (unsigned)(g_waited_us / 1000));
    if (g_damaged) LOGW("in-order", "%u pieces were damaged on the memory card and came from their packages: the file is made anew", g_damaged);
    if (g_state == RUNS) {
        g_state = ENDS;
        pthread_cond_broadcast(&g_room);
        while (g_state != OFF) pthread_cond_wait(&g_news, &g_lock);
    }
    g_state = OFF;
    forget();
    return !had || good || (g_found + g_direct + g_missed < 100 && !g_damaged);
}
static void drop(void) { char path[300]; path_of(path, sizeof path, ""); remove(path); }
void in_order_end(void) {
    pthread_mutex_lock(&g_lock);
    if (!stop()) drop();
    finish_new();
    pthread_mutex_unlock(&g_lock);
}
void in_order_drop(void) {
    pthread_mutex_lock(&g_lock);
    stop();
    give_up();
    g_drops = true;
    const bool home = g_home;
    for (int i = 0; i < 2; i++) { g_home = i; drop(); }
    g_home = home;
    pthread_mutex_unlock(&g_lock);
}
