// A small picture of every building, for the moment until the real one is there.
//
// While the map moves quickly over a full town, a hundred new pictures a second are needed. The memory card and the unpacking give half of that, so up to 0.4.5 there
// was only grass for up to four seconds, and then one building after the other popped up. No order of reading helps against that. But a picture
// with a quarter of the width and of the height is a sixteenth of the work (the largest ones: an eighth of each). Those of all buildings of the biggest town are 3 to 4 MB, packed. So they stay in memory. One is
// unpacked and made large again, with everything in between smoothed, in less than a millisecond; it goes to the place where the real one goes a moment later,
// so nothing moves when that comes: the building only gets sharp.
//
// They are made on the Vita by the thread that reads pictures, when it has nothing else to do, once for each town and set of packages (<data>/app/small.bin).
#include "small.h"
#include "pack.h"
#include "../android/bionic.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <arm_neon.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAGIC "TSTOsml2"
enum { MOST = 8000, ROWS = 1 << 14, CHUNK = 256 << 10, CHUNKS = 24, LARGE = 288, WIDEST = 1024, MOST_BYTES = 40 << 10 };             // CHUNKS: 6 MB at most; MOST_BYTES: of a small one
typedef struct { char magic[8]; uint32_t content, unused; } Head;
typedef struct { uint64_t name; uint16_t w, h, packed, unused; } One;        // w, h: of the real one. What is in it follows, up to the next multiple of 8
_Static_assert(sizeof(One) == 16, "it is in a file");

static const One **g_one;                        // where each is
static int g_ones;
static uint16_t g_row[ROWS];                     // 1 + its number, or 0; the next place when somebody else is there
static uint8_t *g_chunk[CHUNKS];
static int g_chunks;
static uint32_t g_used = CHUNK, g_content;       // g_used: of the last one
static bool g_wanted, g_loaded, g_full;
static int g_file = -1;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;                   // of g_one, g_ones and g_row

static uint32_t row_of(uint64_t name) { return (uint32_t)(name ^ name >> 32) % ROWS; }
static const One *find(uint64_t name) {          // (under the lock)
    for (uint32_t r = row_of(name); g_row[r]; r = (r + 1) % ROWS) if (g_one[g_row[r] - 1]->name == name) return g_one[g_row[r] - 1];
    return NULL;
}
static const One *look_up(uint64_t name) {
    pthread_mutex_lock(&g_lock);
    const One *o = g_ones ? find(name) : NULL;
    pthread_mutex_unlock(&g_lock);
    return o;
}
bool small_has(uint64_t name) { return look_up(name) != NULL; }
bool small_is_full(void) { return !g_wanted || g_full; }

static uint32_t size_of(uint32_t packed) { return (uint32_t)sizeof(One) + ((packed + 7) & ~7u); }
static uint8_t *room_for(uint32_t n) {           // behind the last one. (What the graphics have to spare is good enough: it is read a few times a second)
    if (n > CHUNK) return NULL;
    if (g_used + n > CHUNK) {
        uint8_t *c = g_chunks < CHUNKS ? spare_take_slow(CHUNK) : NULL;
        if (!c && g_chunks < CHUNKS) c = spare_take(CHUNK, 16);
        if (!c && g_chunks < CHUNKS && !heap_is_full()) c = heap_take_to_keep(CHUNK);
        if (!c) { g_full = true; return NULL; }
        g_chunk[g_chunks++] = c;
        g_used = 0;
    }
    uint8_t *at = g_chunk[g_chunks - 1] + g_used;
    g_used += n;
    return at;
}
static bool note(const One *o) {
    pthread_mutex_lock(&g_lock);
    if (!g_one) g_one = malloc(MOST * sizeof *g_one);
    const bool ok = g_one && g_ones < MOST && !find(o->name);
    if (ok) {
        uint32_t r = row_of(o->name);
        while (g_row[r]) r = (r + 1) % ROWS;
        g_one[g_ones++] = o;
        g_row[r] = (uint16_t)g_ones;
    }
    if (g_ones == MOST) g_full = true;
    pthread_mutex_unlock(&g_lock);
    return ok;
}

// ---- smaller and larger --------------------------------------------------------------------------------------------------------
static int part_of(int w, int h) { return w > LARGE || h > LARGE ? 8 : 4; }                                    // so many points of the real one, across and down, are one of the small one
static size_t bytes_of(int w, int h) { const int p = part_of(w, h); return (size_t)((w + p - 1) / p) * (size_t)((h + p - 1) / p) * 2; }
void small_shrink(uint16_t *to, const uint16_t *from, int w, int h) {
    const int PART = part_of(w, h);
    const int sw = (w + PART - 1) / PART, sh = (h + PART - 1) / PART;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            uint32_t sum[4] = { 0 }, n = 0;
            for (int j = y * PART; j < (y + 1) * PART && j < h; j++)
                for (int i = x * PART; i < (x + 1) * PART && i < w; i++, n++)
                    for (int k = 0; k < 4; k++) sum[k] += from[j * w + i] >> (12 - 4 * k) & 15;
            uint32_t p = 0;
            for (int k = 0; k < 4; k++) p = p << 4 | (sum[k] + n / 2) / n;
            to[y * sw + x] = (uint16_t)p;
        }
}
// One row of the small one, four (eight) times as wide, each colour in a byte of its own, in eighths (sixteenths). Between two of its points lie four of the large one, at 1, 3, 5 and 7 eighths
static void widen(uint8_t *to, int w, const uint16_t *from, int sw, int PART) {
    const int PAD = PART / 2;                     // the first of the large ones lies before the middle of the first small one
    uint8_t colours[2][4];
    int at = 0;
    for (int x = -1; at < w; x++) {
        for (int s = 0; s < 2; s++) {
            const int i = x + s < 0 ? 0 : x + s >= sw ? sw - 1 : x + s;
            for (int k = 0; k < 4; k++) colours[s][k] = (uint8_t)(from[i] >> (12 - 4 * k) & 15);
        }
        for (int q = x < 0 ? PAD : 0; q < PART && at < w; q++, at++) {
            const int b = 2 * q + 1, a = 2 * PART - b;
            for (int k = 0; k < 4; k++) to[4 * at + k] = (uint8_t)(colours[0][k] * a + colours[1][k] * b);
        }
    }
}
void small_grow(uint16_t *to, int w, int h, const uint16_t *from) {
    static uint8_t rows[2][(WIDEST + 8) * 4];
    const int PART = part_of(w, h);
    const int sw = (w + PART - 1) / PART, sh = (h + PART - 1) / PART;
    uint8_t *up = rows[0], *low = rows[1];
    int up_is = -9, low_is = -9;
    for (int y = 0; y < h; y++) {
        const int over = (y + PART / 2) / PART - 1, q = (y + PART / 2) % PART, a = over < 0 ? 0 : over, b = over + 1 >= sh ? sh - 1 : over + 1;
        if (up_is != a) {
            if (low_is == a) { uint8_t *t = up; up = low; low = t; low_is = up_is; up_is = a; }
            else { widen(up, w, from + a * sw, sw, PART); up_is = a; }
        }
        if (low_is != b) { widen(low, w, from + b * sw, sw, PART); low_is = b; }
        const uint8x8_t wb = vdup_n_u8((uint8_t)(2 * q + 1)), wa = vdup_n_u8((uint8_t)(2 * PART - 1 - 2 * q));
        uint16_t *line = to + y * w;
        for (int x = 0; x < w; x += 8) {
            const uint8x8x4_t u = vld4_u8(up + 4 * x), l = vld4_u8(low + 4 * x);
            uint8x8_t c[4];
            for (int k = 0; k < 4; k++) {
                const uint16x8_t sum = vmlal_u8(vmull_u8(u.val[k], wa), l.val[k], wb);
                c[k] = PART == 4 ? vrshrn_n_u16(sum, 6) : vrshrn_n_u16(sum, 8);
            }
            const uint8x8x2_t p = { { vsli_n_u8(c[3], c[2], 4), vsli_n_u8(c[1], c[0], 4) } };
            if (x + 8 <= w) vst2_u8((uint8_t *)(line + x), p);
            else { uint16_t last[8]; vst2_u8((uint8_t *)last, p); memcpy(line + x, last, (size_t)(w - x) * sizeof *line); }
        }
    }
}

// ---- in and out ------------------------------------------------------------------------------------------------------------------
static bool write_all(const void *data, size_t n) {
    for (size_t done = 0; done < n; ) {
        const int k = plat_write(g_file, (const char *)data + done, n - done);
        if (k <= 0) return false;
        done += (size_t)k;
    }
    return true;
}
bool small_add(uint64_t name, const uint16_t *points, int w, int h) {
    static uint16_t small[MOST_BYTES / 2];
    static union { One one; uint8_t bytes[sizeof(One) + MOST_BYTES]; } out;
    if (small_is_full() || !g_loaded || w < 1 || h < 1 || w > WIDEST || h > WIDEST || bytes_of(w, h) > sizeof small || small_has(name)) return false;
    const size_t raw = bytes_of(w, h);
    small_shrink(small, points, w, h);
    size_t n = pack(out.bytes + sizeof(One), MOST_BYTES, small, raw);
    if (!n || n >= raw) { n = raw; memcpy(out.bytes + sizeof(One), small, n); }          // (as it is)
    out.one = (One){ .name = name, .w = (uint16_t)w, .h = (uint16_t)h, .packed = (uint16_t)n };
    const uint32_t size = size_of((uint32_t)n);
    memset(out.bytes + sizeof(One) + n, 0, size - sizeof(One) - n);
    uint8_t *at = room_for(size);
    if (!at) return false;
    memcpy(at, &out, size);
    if (!note((const One *)(const void *)at)) return false;
    if (g_file >= 0 && !write_all(&out, size)) { plat_close(g_file); g_file = -1; LOGW("small", "cannot write to small.bin (memory card full?)"); }
    return true;
}
bool small_size(uint64_t name, int *w, int *h) {
    const One *o = look_up(name);
    if (o) { *w = o->w; *h = o->h; }
    return o != NULL;
}
bool small_draw(uint64_t name, uint16_t *points, int w, int h) {             // (from one thread at a time)
    static uint16_t small[MOST_BYTES / 2];
    static uint8_t packed[MOST_BYTES];
    const One *o = look_up(name);
    if (!o || o->w != w || o->h != h) return false;
    const size_t n = bytes_of(w, h);
    if (n > sizeof small || o->packed > sizeof packed) return false;
    if (o->packed == n) memcpy(small, o + 1, n);
    else {
        memcpy(packed, o + 1, o->packed);        // (where it lies the processor reads slowly, byte by byte)
        if (!pack_open(small, n, packed, o->packed)) return false;
    }
    small_grow(points, w, h, small);
    return true;
}

// ---- the file --------------------------------------------------------------------------------------------------------------------
void small_start(uint32_t content) { g_content = content; g_wanted = true; }
static int read_some(int h, void *to, size_t n, int64_t at) {
    size_t done = 0;
    while (done < n) {
        const int k = plat_read_at(h, (char *)to + done, n - done, at + (int64_t)done);
        if (k <= 0) break;
        done += (size_t)k;
    }
    return (int)done;
}
bool small_load(void) {
    enum { STEP = 64 << 10 };
    if (g_loaded || !g_wanted) return false;
    const uint64_t begun = plat_us();
    char path[300];
    snprintf(path, sizeof path, "%s/app/small.bin", plat_data_dir());
    g_file = plat_open_more(path);
    Head head = { .content = 0 };
    int64_t at = sizeof head;
    const int64_t size = g_file >= 0 ? plat_size(g_file) : 0;
    if (size >= (int64_t)sizeof head && read_some(g_file, &head, sizeof head, 0) == (int)sizeof head && !memcmp(head.magic, MAGIC, sizeof head.magic) && head.content == g_content) {
        uint8_t *step = heap_take(STEP);
        while (step && at < size) {              // whole ones only; one that was cut off is written over
            const int n = read_some(g_file, step, STEP, at);
            int k = 0;
            for (One o; k + (int)sizeof o <= n; ) {
                memcpy(&o, step + k, sizeof o);
                const uint32_t all = size_of(o.packed);
                if (!o.packed || !o.w || !o.h || o.w > WIDEST || o.h > WIDEST || o.packed > MOST_BYTES || k + (int)all > n) break;
                uint8_t *to = room_for(all);
                if (!to) break;
                memcpy(to, step + k, all);
                note((const One *)(const void *)to);
                k += (int)all;
            }
            if (!k) break;
            at += k;
        }
        heap_give(step);
        if (g_file >= 0 && !plat_seek(g_file, at)) { plat_close(g_file); g_file = -1; }
    } else {
        if (g_file >= 0) plat_close(g_file);
        g_file = plat_open(path, true);
        head = (Head){ .content = g_content };
        memcpy(head.magic, MAGIC, sizeof head.magic);
        if (g_file >= 0 && !write_all(&head, sizeof head)) { plat_close(g_file); g_file = -1; }
    }
    g_loaded = true;
    LOGI("small", "%d small pictures, %d KB, are in memory (read in %u ms)", g_ones, small_count().kb, (unsigned)((plat_us() - begun) / 1000));
    return true;
}
SmallCount small_count(void) { return (SmallCount){ g_ones, g_chunks ? (int)(((uint32_t)(g_chunks - 1) * CHUNK + g_used) >> 10) : 0, g_loaded }; }
