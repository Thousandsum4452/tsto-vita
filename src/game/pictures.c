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
// comes from the thread, too, and is there a few frames later; what isn't is read as always, and goes into the album for the next time. (Only the first frames of a town
// wait: it is to be whole when the curtain goes up.)
//
// What is nearest is read first, and how near something is changes while it waits. When a hundred and sixty are waiting the farthest has to ask again;
// nobody reads in the frame because the thread has too much to do. (Up to 0.4.0 the game did, 150 in half a minute of moving over a big town.)
#include "pictures.h"
#include "packed.h"
#include "pages.h"
#include "pace.h"
#include "../content/album.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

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

enum { MOST = 160, LATERS = 512, SIZES = 2048, PATIENCE = 90, PATIENCE_WAITS = 60, BUFFERS = 6, BUFFER = 256 * 256 * 2 + 16, MOST_BYTES = 1 << 20, MOST_THERE = 6 << 20, SMALL = 16 << 10, UPLOAD_US = 9000, STACK = 128 << 10 };
typedef enum { NONE, WAITS, IS_READ, THERE, FAILED, UNWANTED } State;         // UNWANTED: the thread is at it, and nobody wants it any more
typedef struct { State state; Files *files; Pages *of; uint32_t place; Name name; Wanted wanted; uint8_t *data; uint32_t size; unsigned since; uint32_t asked; } Picture;      // of: NULL while only its size is asked for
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
static unsigned g_missing, g_missing_frames;     // (only the frame counts these)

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
static bool from_album(const Name *name, uint8_t **data, uint32_t *size) {
    const int i = album_find(key_of(name));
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
bool pictures_put_in_album(const void *name) {
    uint8_t *data;
    uint32_t size;
    Name n;
    memcpy(&n, name, sizeof n);
    if (!g_files) return false;
    const bool ok = from_package(g_files, &n, &data, &size);
    pthread_mutex_lock(&g_lock);
    give(data);
    pthread_mutex_unlock(&g_lock);
    return ok;
}
static bool (*g_idle)(void);
void pictures_when_idle(bool (*work)(void)) { g_idle = work; }

// Those the game read itself: the thread puts them into the album when it has nothing else to do
enum { MISSED = 256 };
static Name g_missed[MISSED];
static unsigned g_missed_n, g_missed_done;       // (under the lock)
static bool put_missed(void) {
    pthread_mutex_lock(&g_lock);
    const bool is = g_missed_done != g_missed_n;
    const Name name = g_missed[g_missed_done % MISSED];
    g_missed_done += is;
    pthread_mutex_unlock(&g_lock);
    if (is && album_find(key_of(&name)) < 0) pictures_put_in_album(&name);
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
                const bool more = put_missed() || album_put_pieces() || g_idle();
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
        const bool ok = from_album(&name, &data, &size) || from_package(files, &name, &data, &size);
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
        free(nothing);
        nothing = calloc(1, need);
        room = nothing ? need : 0;
        if (!nothing) return;
    }
    const int x = (int)(e->u * (float)e->page_w), y = (int)(e->v * (float)e->page_h);
    if (right > 0) g_upload(0x0de1, 0, x + e->w, y, right, h > e->h ? h : e->h, 0x1908, p->type, nothing);
    if (low > 0 && e->w > 0) g_upload(0x0de1, 0, x, y + e->h, e->w, low, 0x1908, p->type, nothing);
}
static void load_now(Pages *p, const Name *name, uint32_t place, const Wanted *wanted, const PictureFile *data) {
    const Entry *e = p->places[place];
    const int w = e->w < p->w ? e->w : p->w, h = e->h < p->h ? e->h : p->h;
    const Decoded before = *g_decoded;
    g_given = data;
    g_load(p, name, place, wanted);
    g_given = NULL;
    if (data) *g_decoded = before;
    pages_got(name);
    clear_edge(p, e, w, h);
}

static bool is_right(const Pages *p, const PictureFile *f, uint32_t size) {
    return size >= sizeof *f && f->w && f->h && f->w <= p->w && f->h <= p->h && size - sizeof *f >= bytes_of(p, f->w, f->h);
}
// false: it isn't one for the thread
static bool read_later(Pages *p, const Name *name, uint32_t place, const Wanted *wanted, bool in_album) {
    if (!is_whole_file(wanted) || (!in_album && !can_be_later(name)) || !reader_runs()) return false;
    Picture *q = new_picture(p->files, name, wanted->distance);
    if (!q) return false;
    q->of = p;
    q->place = place;
    q->wanted = *wanted;
    g_waiting++;
    return true;
}
static uint32_t g_upload_us;                     // so much of this frame went into giving pictures to the graphics
static void load_picture(Pages *p, const Picture *one) {
    const uint64_t begun = plat_us();
    const PictureFile *data = (const PictureFile *)(const void *)one->data;
    load_now(p, &one->name, one->place, &one->wanted, one->state == THERE && is_right(p, data, one->size) ? data : NULL);
    g_upload_us += (uint32_t)(plat_us() - begun);
}
static void load(Pages *p, const Name *name, uint32_t place, const Wanted *wanted) {
    enum { FIRST_TURNS = 4 };
    const bool in_album = is_whole_file(wanted) && album_find(key_of(name)) >= 0, first = pace_turn() < FIRST_TURNS;
    if (in_album && first) {
        Picture now = { .state = THERE, .name = *name, .place = place, .wanted = *wanted };
        if (from_album(name, &now.data, &now.size)) {
            load_picture(p, &now);
            pthread_mutex_lock(&g_lock);
            give(now.data);
            pthread_mutex_unlock(&g_lock);
            g_count.at_once++;
            return;
        }
    }
    if (g_waiting || g_early || g_laters || in_album) {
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
                if (q->state == THERE && (q->size <= SMALL || g_upload_us < UPLOAD_US)) { now = *q; memset(q, 0, sizeof *q); continue; }
                g_waiting++;
                later = true;
            } else if (q->of == p && (is_it || q->place == place)) forget(q);  // whatever was to go there isn't any more
        }
        if (!later && !now.data) later = read_later(p, name, place, wanted, in_album);
        pthread_mutex_unlock(&g_lock);
        if (now.data) {
            load_picture(p, &now);
            pthread_mutex_lock(&g_lock);
            give(now.data);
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
    if (!can_be_later(name) && !g_early) return g_size_of(all, name, kind, from, part);
    int size = -1;                               // (nothing yet: it asks again in the next frame)
    bool failed = false;
    pthread_mutex_lock(&g_lock);
    Picture *q = NULL;
    for (int i = 0; i < MOST && !q; i++) if (is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name)) q = &g_picture[i];
    const float *distance = can_be_later(name);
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
static const Entry *look_up(void *all, const Name *name) {
    const Entry *e = NULL;
    bool waits = false;
    for (int i = 0, left = g_waiting; left > 0 && !waits && i < MOST; i++) {
        if (!g_picture[i].of || !is_wanted(&g_picture[i])) continue;
        waits = is_same(&g_picture[i].name, name);
        left--;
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
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST; i++) if (is_wanted(&g_picture[i])) forget(&g_picture[i]);
    pthread_mutex_unlock(&g_lock);
    g_let_go(all);
}

void pictures_new_frame(void) {
    g_laters = 0;
    g_upload_us = 0;
    g_frame++;
    if (!g_waiting && !g_early) return;
    pthread_mutex_lock(&g_lock);
    while (g_upload_us < UPLOAD_US) {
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
        pthread_mutex_lock(&g_lock);
        give(one.data);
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
    g_missing = g_missing_frames = 0;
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
void pictures_apply(const SoModule *m) {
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
