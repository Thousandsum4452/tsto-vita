// The pictures of buildings that come near are read by a thread.
//
// When a building wakes up its picture has to be read from the card (3 to 7 ms on a Vita), unpacked and given to the graphics. While somebody moves over
// a big town that is a few in every frame, and after a jump to a quest a hundred at once: a second in which nothing moves. Reading and unpacking are done by a thread here,
// and the frame only gives what is there to the graphics, for a few milliseconds. Until then the building isn't drawn, as it wasn't in the
// frames before; mostly it is still outside the picture. Where somebody is seen already (people walk, a fountain runs: each step is a picture of
// its own) the next picture is needed at once, and is read as before.
//
// The game has a place for a picture before it reads it (pages.c). So all it has to know is that there is nothing in that place yet (look_up).
// And before it has the place it opens the file to see how big the picture is (size_of). The thread does that as well: until it knows, the
// building didn't ask. By then the picture is there too.
#include "pictures.h"
#include "packed.h"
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
typedef struct { float distance; uint32_t a, part; uint32_t b[2]; } Wanted;  // part 2: it begins somewhere in the file

enum { MOST = 160, LATERS = 256, SIZES = 2048, PATIENCE = 90, BUFFERS = 6, BUFFER = 256 * 256 * 2 + 16, MOST_BYTES = 1 << 20, MOST_THERE = 16, UPLOAD_US = 9000, STACK = 128 << 10 };
typedef enum { NONE, WAITS, IS_READ, THERE, FAILED, UNWANTED } State;         // UNWANTED: the thread is at it, and nobody wants it any more
typedef struct { State state; Files *files; Pages *of; uint32_t place; Name name; Wanted wanted; uint8_t *data; uint32_t size; unsigned since; } Picture;      // of: NULL while only its size is asked for
static Picture g_picture[MOST];
static int g_waiting;                            // so many places have nothing in them yet
static int g_early;                              // so many are read before they have a place
static struct { Name name; uint16_t w, h; } g_size[SIZES];                    // how big the pictures are that were read here
static unsigned g_frame;
static uint8_t *g_buffer[BUFFERS];               // most are of one size
static bool g_buffer_used[BUFFERS];
static Name g_later[LATERS];
static int g_laters;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_work = PTHREAD_COND_INITIALIZER;
static bool g_runs;
static PicturesRead g_count;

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
void pictures_later(const void *name) {
    if (g_laters < LATERS) memcpy(&g_later[g_laters++], name, sizeof(Name));
}
static bool can_be_later(const Name *name) {
    for (int i = 0; i < g_laters; i++) if (is_same(&g_later[i], name)) return true;
    return false;
}

// ---- memory for them (under the lock) ------------------------------------------------------------------------------------------
static uint8_t *take(uint32_t n) {
    for (int i = 0; n <= BUFFER && i < BUFFERS; i++) {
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

// ---- the thread ----------------------------------------------------------------------------------------------------------------
static void *read_pictures(void *unused) {
    (void)unused;
    pthread_mutex_lock(&g_lock);
    for (;;) {
        Picture *p = NULL;
        int there = 0;
        for (int i = 0; i < MOST; i++) {
            Picture *q = &g_picture[i];
            there += q->state == THERE;
            if (q->state == WAITS && (!p || (q->of && !p->of) || (!q->of == !p->of && q->wanted.distance < p->wanted.distance))) p = q;             // (the nearest first)
        }
        if (!p || there >= MOST_THERE) { pthread_cond_wait(&g_work, &g_lock); continue; }
        p->state = IS_READ;
        Files *files = p->files;
        const Name name = p->name;
        pthread_mutex_unlock(&g_lock);
        const uint64_t begun = plat_us();
        PackedFile *f = ((PackedFile *(*)(Files *, const Name *))files->functions[DO_OPEN])(files, &name);
        const uint32_t size = f && packed_is(f) && !f->at && f->entry->size >= sizeof(PictureFile) && f->entry->size <= MOST_BYTES ? f->entry->size : 0;
        pthread_mutex_lock(&g_lock);
        uint8_t *data = size ? take(size) : NULL;
        pthread_mutex_unlock(&g_lock);
        const bool ok = data && packed_read_all(f, data);
        if (f) packed_done(f);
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
static bool is_wanted(const Picture *p) { return p->state != NONE && p->state != UNWANTED; }
static Picture *new_picture(Files *files, const Name *name) {                 // (under the lock)
    for (int i = 0; i < MOST; i++) {
        if (g_picture[i].state != NONE) continue;
        g_picture[i] = (Picture){ .state = WAITS, .files = files, .name = *name, .since = g_frame };
        pthread_cond_signal(&g_work);
        return &g_picture[i];
    }
    return NULL;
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
    clear_edge(p, e, w, h);
}

static bool is_right(const Pages *p, const PictureFile *f, uint32_t size) {
    return size >= sizeof *f && f->w && f->h && f->w <= p->w && f->h <= p->h && size - sizeof *f >= bytes_of(p, f->w, f->h);
}
// false: it isn't one for the thread
static bool read_later(Pages *p, const Name *name, uint32_t place, const Wanted *wanted) {
    if (wanted->part == 2 || !can_be_later(name) || !reader_runs()) return false;
    Picture *q = new_picture(p->files, name);
    if (!q) return false;
    q->of = p;
    q->place = place;
    q->wanted = *wanted;
    g_waiting++;
    return true;
}
static void load(Pages *p, const Name *name, uint32_t place, const Wanted *wanted) {
    if (g_waiting || g_early || g_laters) {
        bool later = false;
        pthread_mutex_lock(&g_lock);
        for (int i = 0; i < MOST; i++) {
            Picture *q = &g_picture[i];
            if (!is_wanted(q)) continue;
            const bool is_it = is_same(&q->name, name);
            if (is_it && !q->of && wanted->part != 2) {                       // it is on its way, or there: now it has a place
                q->of = p;
                q->place = place;
                q->wanted = *wanted;
                g_early--;
                g_waiting++;
                later = true;
            } else if (q->of == p && (is_it || q->place == place)) forget(q);  // whatever was to go there isn't any more
        }
        if (!later) later = read_later(p, name, place, wanted);
        pthread_mutex_unlock(&g_lock);
        if (later) return;
    }
    g_count.at_once++;
    load_now(p, name, place, wanted, NULL);
}

// ---- how big is it? ------------------------------------------------------------------------------------------------------------
static unsigned size_at(const Name *n) { return ((n->a[0] * 31 + n->a[1] * 17 + n->a[2]) * 2654435761u >> 8) % SIZES; }
static int size_for(const AllPages *all, int w, int h) {                      // which pages have places for this
    for (int i = 0; i < 8; i++) if (all->of_size[i] && all->of_size[i]->most_w >= w && all->of_size[i]->most_h >= h) return i;
    return -1;
}
static int size_of(const AllPages *all, const Name *name, uint32_t kind, uint32_t from, uint32_t part) {
    if (kind == 2 && part) return g_size_of(all, name, kind, from, part);
    const unsigned at = size_at(name);
    if (g_size[at].w && is_same(&g_size[at].name, name)) return size_for(all, g_size[at].w, g_size[at].h);
    if (!can_be_later(name) && !g_early) return g_size_of(all, name, kind, from, part);
    int size = -1;                               // (nothing yet: it asks again in the next frame)
    bool failed = false;
    pthread_mutex_lock(&g_lock);
    Picture *q = NULL;
    for (int i = 0; i < MOST && !q; i++) if (is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name)) q = &g_picture[i];
    if (!q && can_be_later(name) && reader_runs() && new_picture(all->files, name)) g_early++;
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
    for (int i = 0; g_waiting && i < MOST; i++)
        if (g_picture[i].of && is_wanted(&g_picture[i]) && is_same(&g_picture[i].name, name)) return NULL;
    return g_look_up(all, name);
}
static void let_go(void *all) {                  // the game gives all its pages back
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST; i++) if (is_wanted(&g_picture[i])) forget(&g_picture[i]);
    pthread_mutex_unlock(&g_lock);
    g_let_go(all);
}

void pictures_new_frame(void) {
    g_laters = 0;
    g_frame++;
    if (!g_waiting && !g_early) return;
    const uint64_t begun = plat_us();
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < MOST && plat_us() - begun < UPLOAD_US; i++) {
        Picture *q = &g_picture[i];
        if (q->state != THERE && q->state != FAILED) continue;
        if (!q->of) {
            if (g_frame - q->since > PATIENCE) forget(q);                     // nobody asked again
            continue;
        }
        Picture one = *q;
        memset(q, 0, sizeof *q);                 // (a free one now)
        g_waiting--;
        pthread_mutex_unlock(&g_lock);
        const PictureFile *data = (const PictureFile *)(const void *)one.data;
        load_now(one.of, &one.name, one.place, &one.wanted, one.state == THERE && is_right(one.of, data, one.size) ? data : NULL);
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
