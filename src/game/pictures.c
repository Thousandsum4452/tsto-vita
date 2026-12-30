// The pictures of buildings that come near are read by a thread.
//
// When a building wakes up its picture has to be read from the card (3 to 7 ms on a Vita), unpacked and given to the graphics. While somebody moves over
// a big town that is a few in every frame, and after a jump to a quest a hundred at once: a second in which nothing moves. Reading and unpacking are done by a thread here,
// and the frame only gives what is there to the graphics, for a few milliseconds. Until then the building isn't drawn, as it wasn't in the
// frames before; mostly it is still outside the picture. Where somebody is seen already (people walk, a fountain runs: each step is a picture of
// its own) the thread reads the next one ahead, and the one before stays until it is there (ahead.c).
//
// The game has a place for a picture before it reads it (pages.c). So all it has to know is that there is nothing in that place yet (look_up).
// And before it has the place it opens the file to see how big the picture is (size_of). The thread does that as well: until it knows, the
// building didn't ask. By then the picture is there too.
//
// Windows ask for pictures as well: the store and the inventory for a hundred at once. The game read each in the frame, two seconds in a big town. What is in the album
// comes from the thread, too, and is there a few frames later, and so does the rest since 0.4.6: while the town is being saved the card answers nobody else, and a
// picture read in the frame then stopped the game for nearly three seconds. (Only the first frames of a town wait: it is to be whole when the curtain goes up.)
//
// What is nearest is read first, and how near something is changes while it waits. When five hundred are waiting the farthest has to ask again. (With a hundred and sixty
// places, up to 0.4.5, a jump into a full place filled them all, and the game read what was left in one frame: up to a second.) And
// nobody reads in the frame because the thread has too much to do. Until a building's picture is there a small one of it is shown, smoothed (content/small.c).
// (Up to 0.4.0 the game did, 150 in half a minute of moving over a big town.)
#include "pictures.h"
#include "packed.h"
#include "pages.h"
#include "pace.h"
#include "../content/album.h"
#include "../content/small.h"
#include "../gfx/batch.h"
#include "../gfx/gl_vita.h"
#include "../gfx/squeeze.h"
#include "../android/bionic.h"
#include "../core/hand.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct { uint32_t a[3]; } Name;
typedef struct { uint32_t page, a; float u, v; uint32_t b[2]; int w, h, page_w, page_h; } Entry;                                     // a place in a page. w, h: of the picture in it
typedef struct { const uintptr_t *functions; } Files;                         // (its functions have a lock of their own)
enum { DO_OPEN = 5 };
typedef struct { uint8_t a[1612]; Entry **places; uint8_t b[8]; Files *files; uint8_t c[16]; uint32_t type; uint8_t d[28]; int w, h, most_w, most_h; } Pages;           // all places of one size
_Static_assert((offsetof(Pages, places) == 1612 && offsetof(Pages, files) == 1624 && offsetof(Pages, type) == 1644 && offsetof(Pages, w) == 1676 &&
                offsetof(Entry, u) == 8 && offsetof(Entry, w) == 24 && offsetof(Entry, page_w) == 32) || sizeof(void *) != 4, "the game's layout");
typedef struct { uint16_t kind[2], w, h; uint8_t pixels[]; } PictureFile;
typedef struct { uint8_t a[28]; const Pages *of_size[8]; Files *files; } AllPages;
_Static_assert(offsetof(AllPages, files) == 60 || sizeof(void *) != 4, "the game's layout");
typedef struct { float distance; int size; uint32_t kind, from; uint8_t is_part, b[3]; } Wanted;                                       // kind 2 and is_part: it begins at `from` in the file
static bool is_whole_file(const Wanted *w) { return w->kind != 2 || !w->is_part; }

enum { FILLED = 4096, MOST = 512, LATERS = 512, SIZES = 2048, PATIENCE = 90, PATIENCE_WAITS = 60, BUFFERS = 6, BUFFER = 256 * 256 * 2 + 16, MOST_BYTES = 1 << 20, MOST_THERE = 6 << 20, SMALL = 16 << 10, UPLOAD_US = 9000, SMALL_US = 6000, MANY = 12, MANY_US = 24000, STACK = 128 << 10 };
typedef enum { NONE, WAITS, IS_READ, THERE, FAILED, UNWANTED } State;         // UNWANTED: the thread is at it, and nobody wants it any more
typedef struct { State state; Files *files; Pages *of; uint32_t place; Name name; Wanted wanted; uint8_t *data; uint32_t size; unsigned since; uint32_t asked; bool needed, shown; } Picture;      // of: NULL while only its size is asked for; needed: it was to be drawn already; shown: as a small one
static Picture g_picture[MOST];
static int g_waiting;                            // so many places have nothing in them yet
static int g_early;                              // so many are read before they have a place
static struct { Name name; uint16_t w, h; } g_size[SIZES];                    // how big the pictures are that were read here
static unsigned g_frame;
static uint8_t *g_buffer[BUFFERS];               // most are of one size
static bool g_buffer_used[BUFFERS];
static struct { Name name; float distance; } g_later[LATERS];
static int g_laters;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_work = PTHREAD_COND_INITIALIZER;
static bool g_runs, g_woken;                    // woken: there is something to do when nobody waits
static PicturesRead g_count;
static unsigned g_missing, g_missing_frames, g_smalls, g_held;     // (only the frame counts these)

static void (*g_load)(Pages *p, const Name *name, uint32_t place, const Wanted *wanted);
static int (*g_decode)(Pages *p, const Name *name, const Wanted *wanted, int size[2]);
static const Entry *(*g_look_up)(void *all, const Name *name);
static void (*g_let_go)(void *all);
static int (*g_size_of)(const AllPages *all, const Name *name, uint32_t kind, uint32_t from, uint32_t part);
static void (*g_upload)(uint32_t target, int level, int x, int y, int w, int h, uint32_t format, uint32_t type, const void *data);
typedef struct { uint8_t a[12]; const uint8_t *pixels; uint32_t room; } Decoded;                     // where the game has the picture it read last
static Decoded *g_decoded;

static uint32_t bytes_of(const Pages *p, int w, int h) { return (uint32_t)w * (uint32_t)h * (p->type == 0x1401 ? 4 : 2); }          // (0x1401: a byte for each colour)
static bool is_same(const Name *a, const Name *b) { return a->a[1] == b->a[1] && a->a[0] == b->a[0] && a->a[2] == b->a[2]; }
void pictures_later(const void *name, float distance) {
    if (g_laters == LATERS) return;
    memcpy(&g_later[g_laters].name, name, sizeof(Name));
    g_later[g_laters++].distance = distance;
}
enum { MOVING = 4096 };
static uint32_t g_moving[2][MOVING / 32];        // in this turn and the one before: a bit for each, by its name
static uint32_t moving_bit(const Name *n) { return ((n->a[0] * 31 + n->a[1]) * 2654435761u ^ n->a[2] * 40503u) >> 20; }
static const void *g_mover[MOVING];              // where those who move have the names of their pictures
static uint32_t mover_row(const void *at) { return (uint32_t)((uintptr_t)at >> 3) * 2654435761u >> 20; }
void pictures_moves(const void *name, bool drawn) {
    g_mover[mover_row(name)] = name;
    if (!drawn) return;
    static uint32_t turn;
    if (turn != pace_turn()) {
        turn = pace_turn();
        memcpy(g_moving[1], g_moving[0], sizeof g_moving[1]);
        memset(g_moving[0], 0, sizeof g_moving[0]);
    }
    Name n;
    memcpy(&n, name, sizeof n);
    g_moving[0][moving_bit(&n) / 32] |= 1u << moving_bit(&n) % 32;
}
static bool is_moving(const Name *n) { return (g_moving[0][moving_bit(n) / 32] | g_moving[1][moving_bit(n) / 32]) >> moving_bit(n) % 32 & 1; }
static const float *can_be_later(const Name *name) {                          // how far away it is, or NULL
    for (int i = 0; i < g_laters; i++) if (is_same(&g_later[i].name, name)) return &g_later[i].distance;
    return NULL;
}

// ---- memory for them (under the lock) ------------------------------------------------------------------------------------------
static uint8_t *take(uint32_t n) {
    for (int i = 0; n > SMALL && n <= BUFFER && i < BUFFERS; i++) {
        if (g_buffer_used[i] || (!g_buffer[i] && !(g_buffer[i] = heap_take(BUFFER)))) continue;
        g_buffer_used[i] = true;
        return g_buffer[i];
    }
    return heap_take(n);
}
static void give(uint8_t *data) {
    for (int i = 0; i < BUFFERS; i++) if (data && g_buffer[i] == data) { g_buffer_used[i] = false; return; }
    heap_give(data);
}

// A picture as it is in its file, from the album (content/album.c) or from its package; then it goes into the album, too
static uint64_t key_of(const Name *n) { return album_name(packed_text(n->a[0]), packed_text(n->a[1])); }
static uint8_t *take_locked(uint32_t n) {
    pthread_mutex_lock(&g_lock);
    uint8_t *data = take(n);
    pthread_mutex_unlock(&g_lock);
    return data;
}
// Squeezed (gfx/squeeze.c), as far as they go into such a page: the album has them that way as well, beside the others. They are made when nothing else is to be done, and those
// that are wanted before it on the way, quickly (the good ones take 25 ms on a Vita)
enum { SQUEEZED = 0x5153, WIDE = 128 };          // in the picture's `kind`
#define SQUEEZED_NAME 0x9e3779b97f4a7c15ull
static bool is_squeezed(const PictureFile *f) { return f->kind[0] == SQUEEZED && f->kind[1] == SQUEEZED; }
static bool goes_squeezed(int w, int h) { return gl_squeezes() && (w >= WIDE || h >= WIDE) && !(w <= 256 && h > 256); }          // (the high ones have small pages)
static bool is_16_bits(const PictureFile *f, uint32_t size) {
    const uint32_t points = (uint32_t)f->w * f->h, bytes = size - (uint32_t)sizeof *f;
    return bytes >= points * 2 && bytes < points * 3;
}
int pictures_in_album(const void *name) {
    Name n;
    memcpy(&n, name, sizeof n);
    const uint64_t key = key_of(&n);
    const int squeezed = gl_squeezes() ? album_find(key ^ SQUEEZED_NAME) : -1;
    return squeezed >= 0 ? squeezed : album_find(key);
}
static bool lacks_squeezed(uint64_t key) {
    const int i = gl_squeezes() ? album_find(key) : -1;
    if (i < 0) return false;
    const AlbumPicture p = album_picture(i);
    return goes_squeezed(p.w, p.h) && album_find(key ^ SQUEEZED_NAME) < 0 && p.size - sizeof(PictureFile) < (uint32_t)p.w * p.h * 3;
}
static uint8_t *squeeze_file(const PictureFile *f, bool quick, uint32_t *size) {
    *size = (uint32_t)sizeof *f + squeezed_size(f->w, f->h);
    PictureFile *to = (PictureFile *)(void *)take_locked(*size);
    if (!to) return NULL;
    *to = (PictureFile){ .kind = { SQUEEZED, SQUEEZED }, .w = f->w, .h = f->h };
    squeeze((const uint16_t *)(const void *)f->pixels, f->w, f->h, quick, to->pixels);
    return (uint8_t *)to;
}
static void give_locked(uint8_t *data) { pthread_mutex_lock(&g_lock); give(data); pthread_mutex_unlock(&g_lock); }
static void put_squeezed(uint64_t key, const PictureFile *f, uint32_t size) {
    if (!is_16_bits(f, size)) return;
    uint32_t n;
    uint8_t *data = squeeze_file(f, false, &n);
    z_stream z = { 0 };
    const uint32_t room = n + 1024;
    uint8_t *packed = data ? heap_take(room) : NULL;
    if (packed && deflateInit2(&z, 6, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) == Z_OK) {
        z.next_in = data;
        z.avail_in = n;
        z.next_out = packed;
        z.avail_out = room;
        if (deflate(&z, Z_FINISH) == Z_STREAM_END) album_add(key ^ SQUEEZED_NAME, packed, (uint32_t)z.total_out, n, f->w, f->h);
        deflateEnd(&z);
    }
    heap_give(packed);
    give_locked(data);
}
// (the thread) On the way to a squeezed page, when the album has it only as it was. No memory: it stays as it is, and is squeezed when it is put there
static void squeeze_on_the_way(uint8_t **data, uint32_t *size) {
    const PictureFile *f = (const PictureFile *)(const void *)*data;
    if (is_squeezed(f) || !goes_squeezed(f->w, f->h) || !is_16_bits(f, *size)) return;
    uint32_t n;
    uint8_t *squeezed = squeeze_file(f, true, &n);
    if (!squeezed) return;
    give_locked(*data);
    *data = squeezed;
    *size = n;
}
static bool from_album(int i, uint8_t **data, uint32_t *size) {
    if (i < 0) return false;
    *size = album_picture(i).size;
    *data = *size >= sizeof(PictureFile) && *size <= MOST_BYTES ? take_locked(*size) : NULL;
    if (*data && album_read(i, *data)) return true;
    if (*data) { pthread_mutex_lock(&g_lock); give(*data); pthread_mutex_unlock(&g_lock); }
    *data = NULL;
    return false;
}
static bool from_package(Files *files, const Name *name, uint8_t **data, uint32_t *size) {
    PackedFile *f = ((PackedFile *(*)(Files *, const Name *))files->functions[DO_OPEN])(files, name);
    *size = f && packed_is(f) && !f->at && f->entry->size >= sizeof(PictureFile) && f->entry->size <= MOST_BYTES ? f->entry->size : 0;
    *data = *size ? take_locked(*size) : NULL;
    uint8_t *packed = *data ? packed_read_as_is(f) : NULL;
    const bool ok = packed ? packed_unpack(f, packed, *data) : *data && packed_read_all(f, *data);
    const PictureFile *p = (const PictureFile *)(const void *)*data;
    if (ok && packed) album_add(key_of(name), packed, f->entry->packed_size, *size, p->w, p->h);
    heap_give(packed);
    if (f) packed_done(f);
    return ok;
}
static Files *g_files;
static void (*g_name_file)(Name *n, const char *text);
uint8_t *pictures_file(const char *file, uint32_t *size) {
    Name n = { { 0 } };
    uint8_t *data = NULL;
    if (!g_files || !g_name_file) return NULL;
    g_name_file(&n, file);
    if (from_package(g_files, &n, &data, size)) return data;
    if (data) give_locked(data);
    return NULL;
}
void pictures_file_done(uint8_t *data) { if (data) give_locked(data); }
static void add_small(const Name *n, const uint8_t *data, uint32_t size) {     // (the thread that reads)
    const PictureFile *p = (const PictureFile *)(const void *)data;
    const uint64_t key = key_of(n);
    if (small_is_full() || small_has(key) || is_moving(n) || size < sizeof *p) return;
    if (!is_squeezed(p) && is_16_bits(p, size)) small_add(key, (const uint16_t *)(const void *)p->pixels, p->w, p->h);      // (16 bits a point)
}
bool pictures_are_prepared(const void *name) {
    Name n;
    memcpy(&n, name, sizeof n);
    const uint64_t key = key_of(&n);
    return album_find(key) >= 0 && (small_has(key) || small_is_full()) && !lacks_squeezed(key);
}
bool pictures_prepare(const void *name) {
    uint8_t *data = NULL;
    uint32_t size = 0;
    Name n;
    memcpy(&n, name, sizeof n);
    if (!g_files) return false;
    const uint64_t key = key_of(&n);
    const bool was_there = album_find(key) >= 0;
    if (pictures_are_prepared(name)) return false;
    const bool ok = (was_there && from_album(album_find(key), &data, &size)) || from_package(g_files, &n, &data, &size);
    if (ok) add_small(&n, data, size);
    const bool squeezes = ok && lacks_squeezed(key);
    if (squeezes) put_squeezed(key, (const PictureFile *)(const void *)data, size);
    pthread_mutex_lock(&g_lock);
    give(data);
    pthread_mutex_unlock(&g_lock);
    return ok && (!was_there || squeezes);
}
static bool (*g_idle)(void);
void pictures_when_idle(bool (*work)(void)) { g_idle = work; }

// Those the game read itself: the thread puts them into the album when it has nothing else to do
enum { MISSED = 256 };
static Name g_missed[MISSED];
static unsigned g_missed_n, g_missed_done;       // (under the lock)
// And those that were waited for and had no small one: parts of buildings that move, for the most part. Everybody knows only the main picture of a building beforehand (around.c), so up to
// 0.4.6 a stage or a mill had its small one and what turns on it popped up. The next time there is one for each
static Name g_no_small[MISSED];
static unsigned g_no_small_n, g_no_small_done;   // (under the lock)
static void wants_small(const Name *name) {
    static uint32_t asked[256];                  // (the same one is missing in many frames)
    const uint64_t key = key_of(name);
    uint32_t *a = &asked[(uint32_t)(key ^ key >> 24) % 256];
    if (*a == (uint32_t)(key >> 8) || small_is_full() || g_no_small_n - g_no_small_done == MISSED) return;
    *a = (uint32_t)(key >> 8);
    g_no_small[g_no_small_n++ % MISSED] = *name;
    g_woken = true;
}
static bool make_missing_small(void) {
    pthread_mutex_lock(&g_lock);
    const bool is = g_no_small_done != g_no_small_n;
    const Name name = g_no_small[g_no_small_done % MISSED];
    g_no_small_done += is;
    pthread_mutex_unlock(&g_lock);
    if (is) pictures_prepare(&name);
    return is;
}
static bool put_missed(void) {
    pthread_mutex_lock(&g_lock);
    const bool is = g_missed_done != g_missed_n;
    const Name name = g_missed[g_missed_done % MISSED];
    g_missed_done += is;
    pthread_mutex_unlock(&g_lock);
    if (is) pictures_prepare(&name);
    return is;
}

// ---- the thread ----------------------------------------------------------------------------------------------------------------
static void *read_pictures(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HELPS);
    pthread_mutex_lock(&g_lock);
    for (;;) {
        Picture *p = NULL;
        uint32_t there = 0;                      // so much was read and isn't with the graphics yet
        for (int i = 0; i < MOST; i++) {
            Picture *q = &g_picture[i];
            there += q->state == THERE ? q->size : 0;
            if (q->state == WAITS && (!p || q->wanted.distance < p->wanted.distance || (q->wanted.distance <= p->wanted.distance && q->asked - p->asked > UINT32_MAX / 2))) p = q;          // (the nearest first, then whoever asked first)
        }
        if (!p || there >= MOST_THERE) {
            const bool may = !p && g_idle && g_woken;
            g_woken = false;
            if (may) {
                pthread_mutex_unlock(&g_lock);
                const bool more = put_missed() || make_missing_small() || album_put_pieces() || g_idle();
                pthread_mutex_lock(&g_lock);
                g_woken |= more;
            } else pthread_cond_wait(&g_work, &g_lock);
            continue;
        }
        p->state = IS_READ;
        Files *files = p->files;
        const Name name = p->name;
        pthread_mutex_unlock(&g_lock);
        const uint64_t begun = plat_us();
        uint8_t *data = NULL;
        uint32_t size = 0;
        const bool ok = from_album(pictures_in_album(&name), &data, &size) || from_package(files, &name, &data, &size);
        // One that was wanted before it was here gets its small one at once: then nobody waits for it a second time, also when the game is never at rest
        if (ok && __atomic_load_n(&p->needed, __ATOMIC_RELAXED)) add_small(&name, data, size);
        if (ok) squeeze_on_the_way(&data, &size);
        const uint32_t us = (uint32_t)(plat_us() - begun);
        pthread_mutex_lock(&g_lock);
        p->data = data;
        p->size = size;
        g_count.read++;
        g_count.ms += (us + 500) / 1000;
        if (p->state == UNWANTED) { give(p->data); p->data = NULL; p->state = NONE; }
        else p->state = ok ? THERE : FAILED;
    }
    return NULL;
}
static bool reader_runs(void) {
    if (g_runs) return true;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    g_runs = pthread_create(&t, &a, read_pictures, NULL) == 0;
    pthread_attr_destroy(&a);
    return g_runs;
}
static void forget(Picture *p) {                 // (under the lock)
    if (p->of) g_waiting--;
    else g_early--;
    if (p->state == IS_READ) p->state = UNWANTED;
    else {
        give(p->data);
        memset(p, 0, sizeof *p);
    }
}
void pictures_wake(void) {
    if (!reader_runs()) return;
    pthread_mutex_lock(&g_lock);
    g_woken = true;
    pthread_cond_signal(&g_work);
    pthread_mutex_unlock(&g_lock);
}
static bool is_wanted(const Picture *p) { return p->state != NONE && p->state != UNWANTED; }
static Picture *new_picture(Files *files, const Name *name, float distance) {                      // (under the lock)
    Picture *p = NULL, *farthest = NULL;
    for (int i = 0; i < MOST && !p; i++) {
        Picture *q = &g_picture[i];
        if (q->state == NONE) p = q;
        else if (q->state == WAITS && !q->of && q->wanted.distance > distance && (!farthest || q->wanted.distance > farthest->wanted.distance)) farthest = q;
    }
    if (!p && farthest) forget(p = farthest);    // (whoever wanted that one asks again)
    if (!p) return NULL;
    static uint32_t asked;
    *p = (Picture){ .state = WAITS, .files = files, .name = *name, .since = g_frame, .asked = ++asked, .wanted.distance = distance };
    pthread_cond_signal(&g_work);
    return p;
}

// ---- into the page -------------------------------------------------------------------------------------------------------------
static const PictureFile *g_given;               // the game is to take this one instead of reading it
static int decode(Pages *p, const Name *name, const Wanted *wanted, int size[2]) {
    if (!g_given) return g_decode(p, name, wanted, size);
    g_decoded->pixels = g_given->pixels;
    size[0] = g_given->w;
    size[1] = g_given->h;
    return 1;
}
// Where the picture that was in this place before was bigger, its edge would still be there. (The game filled the whole place with nothing first, each time.)
static void clear_edge(const Pages *p, const Entry *e, int w, int h) {
    static uint8_t *nothing;
    static uint32_t room;
    const int right = w - e->w, low = h - e->h;
    if (right <= 0 && low <= 0) return;
    const uint32_t need = (uint32_t)(w > e->w ? w : e->w) * (uint32_t)(h > e->h ? h : e->h) * 4;
    if (need > room) {
        hand_wait();                             // (it may still copy from there)
        free(nothing);
        nothing = calloc(1, need);
        room = nothing ? need : 0;
        if (!nothing) return;
    }
    const int x = (int)(e->u * (float)e->page_w), y = (int)(e->v * (float)e->page_h);
    batch_aside(true);                           // (after the picture that was there before, if that one is still on its way)
    if (right > 0) g_upload(0x0de1, 0, x + e->w, y, right, h > e->h ? h : e->h, 0x1908, p->type, nothing);
    if (low > 0 && e->w > 0) g_upload(0x0de1, 0, x, y + e->h, e->w, low, 0x1908, p->type, nothing);
    batch_aside(false);
}
static unsigned g_filled[FILLED];                // in which frame a place got another picture the last time (one for some places together)
static unsigned *filled_at(const Entry *e) { return &g_filled[((uint32_t)(uintptr_t)e >> 3) * 2654435761u >> 20]; }
static bool filled_since(const Entry *e, unsigned frame) { return *filled_at(e) > frame; }
static void load_now(Pages *p, const Name *name, uint32_t place, const Wanted *wanted, const PictureFile *data) {
    const Entry *e = p->places[place];
    *filled_at(e) = g_frame;
    const int w = e->w < p->w ? e->w : p->w, h = e->h < p->h ? e->h : p->h;
    const Decoded before = *g_decoded;
    g_given = data;
    batch_aside(data != NULL);
    batch_squeezed(data && is_squeezed(data));
    g_load(p, name, place, wanted);
    batch_squeezed(false);
    batch_aside(false);
    g_given = NULL;
    if (data) *g_decoded = before;
    pages_got(name);
    clear_edge(p, e, w, h);
}

static bool is_right(const Pages *p, const Entry *e, const PictureFile *f, uint32_t size) {
    if (size < sizeof *f || !f->w || !f->h || f->w > p->w || f->h > p->h) return false;
    if (is_squeezed(f)) return e->page_w == GL_SQUEEZED_SIDE && size - sizeof *f >= squeezed_size(f->w, f->h);
    return size - sizeof *f >= bytes_of(p, f->w, f->h);
}
static bool town_is_new(void) { enum { FIRST_TURNS = 4 }; return pace_turn() < FIRST_TURNS; }
// false: it isn't one for the thread
static bool read_later(Pages *p, const Name *name, uint32_t place, const Wanted *wanted, bool first) {
    if (!is_whole_file(wanted) || (first && !can_be_later(name)) || !reader_runs()) return false;
    Picture *q = new_picture(p->files, name, wanted->distance);
    if (!q) return false;
    q->of = p;
    q->place = place;
    q->wanted = *wanted;
    g_waiting++;
    return true;
}
// What it was copied from is given back by the other hand as well: it is the one that copies (gfx/batch.c)
static void give_back(const void *args) {
    pthread_mutex_lock(&g_lock);
    give(*(uint8_t *const *)args);
    pthread_mutex_unlock(&g_lock);
}
static void give_later(uint8_t *data) { if (data) hand_do(give_back, &data, sizeof data, 0); }
static uint32_t g_upload_us;                     // so much of this frame went into giving pictures to the graphics
enum { HAND_US = 14000 };                        // so much the other hand may have to do at a time
static bool may_upload(uint32_t most_us) { return g_upload_us < most_us && hand_left_us() < HAND_US; }
static void load_picture(Pages *p, const Picture *one) {
    const uint64_t begun = plat_us();
    const PictureFile *data = (const PictureFile *)(const void *)one->data;
    load_now(p, &one->name, one->place, &one->wanted, one->state == THERE && is_right(p, p->places[one->place], data, one->size) ? data : NULL);
    g_upload_us += (uint32_t)(plat_us() - begun);
}
static void load(Pages *p, const Name *name, uint32_t place, const Wanted *wanted) {
    const int number = is_whole_file(wanted) ? pictures_in_album(name) : -1;
    const bool in_album = number >= 0, first = town_is_new();
    if (in_album && first) {
        Picture now = { .state = THERE, .name = *name, .place = place, .wanted = *wanted };
        if (from_album(number, &now.data, &now.size)) {
            load_picture(p, &now);
            give_later(now.data);
            g_count.at_once++;
            return;
        }
    }
    if (g_waiting || g_early || g_laters || !first) {
        bool later = false;
        Picture now = { 0 };
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < MOST; i++) {
            Picture *q = &g_picture[i];
            if (!is_wanted(q)) continue;
            const bool is_it = is_same(&q->name, name);
            if (is_it && !q->of && is_whole_file(wanted)) {                    // it is on its way, or there: now it has a place
                q->of = p;
                q->place = place;
                q->wanted = *wanted;
                g_early--;
                if (q->state == THERE && (q->size <= SMALL || may_upload(UPLOAD_US))) { now = *q; memset(q, 0, sizeof *q); continue; }
                g_waiting++;
                later = true;
            } else if (q->of == p && (is_it || q->place == place)) forget(q);  // whatever was to go there isn't any more
        }
        if (!later && !now.data) later = read_later(p, name, place, wanted, first);
        pthread_mutex_unlock(&g_lock);
        if (now.data) {
            load_picture(p, &now);
            give_later(now.data);
            pthread_mutex_lock(&g_lock);
            pthread_cond_signal(&g_work);
            pthread_mutex_unlock(&g_lock);
            return;
        }
        if (later) return;
    }
    g_count.at_once++;
    load_now(p, name, place, wanted, NULL);
    if (in_album || !is_whole_file(wanted) || !g_files) return;
    pthread_mutex_lock(&g_lock);
    if (g_missed_n - g_missed_done < MISSED) g_missed[g_missed_n++ % MISSED] = *name;
    g_woken = true;
    pthread_mutex_unlock(&g_lock);
}

// ---- how big is it? ------------------------------------------------------------------------------------------------------------
static unsigned size_at(const Name *n) { return ((n->a[0] * 31 + n->a[1] * 17 + n->a[2]) * 2654435761u >> 8) % SIZES; }
static int size_for(const AllPages *all, int w, int h) {                      // which pages have places for this
    for (int i = 0; i < 8; i++) if (all->of_size[i] && all->of_size[i]->most_w >= w && all->of_size[i]->most_h >= h) return i;
    return -1;
}
static int size_of(const AllPages *all, const Name *name, uint32_t kind, uint32_t from, uint32_t part) {
    if (kind == 2 && (part & 0xff)) return g_size_of(all, name, kind, from, part);
    g_files = all->files;
    const unsigned at = size_at(name);
    if (g_size[at].w && is_same(&g_size[at].name, name)) return size_for(all, g_size[at].w, g_size[at].h);
    const int known = album_find(key_of(name));
    if (known >= 0) {
        const AlbumPicture p = album_picture(known);
        g_size[at].name = *name;
        g_size[at].w = p.w;
        g_size[at].h = p.h;
        return size_for(all, p.w, p.h);
    }
    const float *distance = can_be_later(name), usual = NEXT_STEP;
    if (!distance && !g_early && town_is_new()) return g_size_of(all, name, kind, from, part);
    if (!distance && !town_is_new()) distance = &usual;                       // (something in a window, mostly)
    int size = -1;                               // (nothing yet: it asks again in the next frame)
    bool failed = false;
    pthread_mutex_lock(&g_lock);
    Picture *q = NULL;
    for (int i = 0; i < MOST && !q; i++) if (is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name)) q = &g_picture[i];
    if (q && !q->of && distance) {               // (the map moves on: what was far away may be the next by now)
        q->wanted.distance = *distance;
        q->since = g_frame;
    }
    if (!q && distance && reader_runs()) { if (new_picture(all->files, name, *distance)) g_early++; }          // (when there is no room for it: another time)
    else if (!q) failed = true;
    else if (q->state == THERE) {
        const PictureFile *f = (const PictureFile *)(const void *)q->data;
        size = size_for(all, f->w, f->h);
        g_size[at].name = *name;
        g_size[at].w = f->w;
        g_size[at].h = f->h;
        q->since = g_frame;
        if (size < 0) forget(q);
    } else if (q->state == FAILED) {
        failed = true;
        forget(q);
    }
    pthread_mutex_unlock(&g_lock);
    return failed ? g_size_of(all, name, kind, from, part) : size;
}
static const Entry *is_there(void *all, const Name *name) {
    const Entry *e = NULL;
    bool waits = false;
    for (int i = 0, left = g_waiting; left > 0 && !waits && i < MOST; i++) {
        Picture *q = &g_picture[i];
        if (!q->of || !is_wanted(q)) continue;
        left--;
        if (!is_same(&q->name, name)) continue;
        q->needed = true;
        if (q->shown) break;
        waits = true;
    }
    if (!waits) e = g_look_up(all, name);
    for (int i = 0; !waits && !e && g_early && i < MOST; i++) waits = is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name);
    if (waits) {
        static unsigned frame;
        g_missing++;
        if (frame != g_frame) { frame = g_frame; g_missing_frames++; }
    }
    return e;
}
// Whoever moves has another picture with each step, and another row of them when he turns round. A new one may be read already and still have no place, or the first one of
// the new row isn't read yet: then he was gone for a frame or two, again and again, most of all while the map moves (up to 0.4.5). So who was drawn in the frame before
// keeps that picture until the new one is there. Each has a place of his own for the name of his picture; by that he is known. (Between two rows it is empty for a moment.)
// The game may have taken the old picture's place back by then, but what is in it stays until another one is put there.
enum { DRAWN = MOVING, LATELY = 3, LONGEST = 60, LONGEST_WITHOUT = 6 };
static struct { const Name *at; Name name; const Entry *entry; unsigned frame, held; } g_drawn[DRAWN];
static const Entry *look_up(void *all, const Name *name) {
    const Entry *e = is_there(all, name);
    const uint32_t k = mover_row(name);
    if (g_mover[k] != name) return e;            // (not in windows: there the same box shows something else a moment later)
    if (e) {
        g_drawn[k].at = name;
        g_drawn[k].name = *name;
        g_drawn[k].entry = e;
        g_drawn[k].frame = g_frame;
        g_drawn[k].held = 0;
    } else if (g_drawn[k].at == name && g_frame - g_drawn[k].frame <= LATELY && !is_same(&g_drawn[k].name, name) && g_drawn[k].held < (name->a[0] ? LONGEST : LONGEST_WITHOUT) && !filled_since(g_drawn[k].entry, g_drawn[k].frame)) {
        e = g_drawn[k].entry;
        g_drawn[k].frame = g_frame;
        g_drawn[k].held++;
        g_held++;
    }
    return e;
}
// ---- ahead of time -------------------------------------------------------------------------------------------------------------
bool pictures_read_ahead(const void *all, const void *name, float distance) {
    pthread_mutex_lock(&g_lock);
    Picture *q = NULL;
    for (int i = 0; i < MOST && !q; i++) if (is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name)) q = &g_picture[i];
    if (q) q->since = g_frame;
    if (q && !q->of && distance < q->wanted.distance) q->wanted.distance = distance;
    const bool there = q && (q->state == THERE || q->state == FAILED);        // (FAILED: the game may try)
    if (!q && reader_runs() && new_picture(((const AllPages *)all)->files, name, distance)) g_early++;
    pthread_mutex_unlock(&g_lock);
    return there;
}
static void let_go(void *all) {                  // the game gives all its pages back
    memset(g_drawn, 0, sizeof g_drawn);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST; i++) if (is_wanted(&g_picture[i])) forget(&g_picture[i]);
    pthread_mutex_unlock(&g_lock);
    g_let_go(all);
}

typedef struct { uint64_t key; uint16_t *points; int w, h; } Large;
static void make_large(const void *args) {
    const Large *l = args;
    if (!small_draw(l->key, l->points, l->w, l->h)) memset(l->points, 0, (size_t)l->w * (size_t)l->h * 2);
}
// What was to be drawn in the last frame and isn't there yet is shown as a small one, the nearest first (under the lock; true: one more may be)
static bool show_small(void) {
    Picture *q = NULL;
    int n = 0;
    for (int i = 0; i < MOST; i++) {
        Picture *k = &g_picture[i];
        if (!k->of || !k->needed || k->shown || (k->state != WAITS && k->state != IS_READ) || k->of->type == 0x1401) continue;
        n++;
        if (!q || k->wanted.distance < q->wanted.distance) q = k;
    }
    // (After a jump all of the picture is new. Three long frames are part of the jump then; half a second of grass isn't)
    static unsigned frame, limit;
    if (frame != g_frame) { frame = g_frame; limit = n > MANY ? MANY_US : SMALL_US; }
    if (!q || !may_upload(limit)) return false;
    q->shown = true;                             // (tried, at least)
    const Name name = q->name;
    const uint64_t key = key_of(&name);
    int w, h;
    const bool moves = is_moving(&name), is = !moves && small_size(key, &w, &h);
    if (!moves && !is) wants_small(&name);
    if (!is || w > q->of->w || h > q->of->h) { q->needed = q->shown = false; return true; }
    Pages *of = q->of;
    const uint32_t place = q->place, size = (uint32_t)(sizeof(PictureFile) + (size_t)w * (size_t)h * 2);
    const Wanted wanted = q->wanted;
    uint8_t *data = take(size);
    pthread_mutex_unlock(&g_lock);
    bool ok = false;
    if (data) {
        const uint64_t begun = plat_us();
        PictureFile *p = (PictureFile *)(void *)data;
        *p = (PictureFile){ .w = (uint16_t)w, .h = (uint16_t)h };
        const Large l = { key, (uint16_t *)(void *)p->pixels, w, h };
        hand_do(make_large, &l, sizeof l, (uint32_t)(w * h) * 2);            // (before it is copied from there: one after the other)
        load_now(of, &name, place, &wanted, p);
        ok = true;
        g_upload_us += (uint32_t)(plat_us() - begun);
        g_smalls++;
    }
    give_later(data);
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST && !ok; i++) if (g_picture[i].of == of && g_picture[i].place == place) g_picture[i].needed = g_picture[i].shown = false;
    return true;
}

void pictures_new_frame(void) {
    g_laters = 0;
    g_upload_us = 0;
    g_frame++;
    if (!g_waiting && !g_early) return;
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST && show_small(); i++) { }
    while (may_upload(UPLOAD_US)) {
        Picture *q = NULL;                       // the nearest of those that are there
        for (int i = 0; i < MOST; i++) {
            Picture *k = &g_picture[i];
            if (k->state != WAITS && k->state != THERE && k->state != FAILED) continue;
            if (!k->of && g_frame - k->since > (k->state == WAITS ? PATIENCE_WAITS : PATIENCE)) forget(k);             // nobody asked again
            else if (k->of && k->state != WAITS && (!q || k->wanted.distance < q->wanted.distance)) q = k;
        }
        if (!q) break;
        Picture one = *q;
        memset(q, 0, sizeof *q);                 // (a free one now)
        g_waiting--;
        pthread_mutex_unlock(&g_lock);
        load_picture(one.of, &one);
        give_later(one.data);
        pthread_mutex_lock(&g_lock);
    }
    pthread_cond_signal(&g_work);
    pthread_mutex_unlock(&g_lock);
}
PicturesRead pictures_count(void) {
    pthread_mutex_lock(&g_lock);
    PicturesRead c = g_count;
    memset(&g_count, 0, sizeof g_count);
    c.waiting = (unsigned)g_waiting;
    c.missing = g_missing;
    c.frames = g_missing_frames;
    c.small = g_smalls;
    g_missing = g_missing_frames = g_smalls = 0;
    pthread_mutex_unlock(&g_lock);
    return c;
}

#define LOAD 0x1351128u
#define DECODE 0x1351a04u
#define LOOK_UP 0x134c4d0u
#define LET_GO 0x134c618u
#define SIZE_OF 0x134c244u
#define UPLOAD 0x198d380u                        // glTexSubImage2D, as the game calls it
#define FILL 0x1351220u                          // in LOAD: is the new picture as big as the one before? Else the whole place is filled with nothing
#define DECODED 0x1a57390u
#define NAME_FILE 0x12dc014u
void pictures_apply(const SoModule *m) {
    static const uint32_t name_file[4] = { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe3a00000u };
    static const struct { uint32_t at, code[4]; } known[] = {
        { LOAD, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b08u } }, { DECODE, { 0xe92d4df0u, 0xe28db018u, 0xe24dd010u, 0xe5900658u } },
        { LOOK_UP, { 0xe92d4df0u, 0xe28db018u, 0xe1a05000u, 0xe5d00080u } }, { LET_GO, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe590001cu } },
        { SIZE_OF, { 0xe92d48f0u, 0xe28db010u, 0xe24dd010u, 0xe1a04000u } },
        { FILL, { 0xaa000030u, 0xe594068cu, 0xe5941690u, 0xe1590000u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "all pictures are read in the frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    if (!memcmp((const void *)(m->base + NAME_FILE), name_file, sizeof name_file)) g_name_file = (void (*)(Name *, const char *))(m->base + NAME_FILE);
    g_upload = (void (*)(uint32_t, int, int, int, int, int, uint32_t, uint32_t, const void *))(m->base + UPLOAD);
    g_decoded = (Decoded *)(m->base + DECODED);
    g_look_up = (const Entry *(*)(void *, const Name *))so_hook_keep(m->base + LOOK_UP, (void *)look_up);
    g_let_go = (void (*)(void *))so_hook_keep(m->base + LET_GO, (void *)let_go);
    g_size_of = (int (*)(const AllPages *, const Name *, uint32_t, uint32_t, uint32_t))so_hook_keep(m->base + SIZE_OF, (void *)size_of);
    g_decode = (int (*)(Pages *, const Name *, const Wanted *, int *))so_hook_keep(m->base + DECODE, (void *)decode);
    g_load = (void (*)(Pages *, const Name *, uint32_t, const Wanted *))so_hook_keep(m->base + LOAD, (void *)load);
    const uint32_t always = 0xea000030u;         // b, not bge: load_now() does what is left of it
    plat_code_write((void *)(m->base + FILL), &always, sizeof always);
    plat_flush_code((void *)(m->base + FILL), sizeof always);
    LOGI("patch", "the pictures of buildings that come near are read by a thread");
}
