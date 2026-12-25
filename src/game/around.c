// The pictures of what stands around the view are in memory before they are needed.
//
// The town's pictures lie side by side in a file, a dozen in a page of 128 KB (content/album.c). Here is what decides which pages are in memory: those with a picture
// of a building up to AROUND screens away, the nearest first, and a little farther ahead of where the map moves. The thread that reads pictures (pictures.c)
// brings them while it has nothing else to do. So a building that comes near only has to be unpacked, two milliseconds in that thread, and nothing waits for the card.
//
// And what is in the file at all. When a town opens, the names of all its buildings' pictures are put in the order in which they stand on the map, street by street,
// and one after the other goes into the file while nothing else is to be done, and a small one of it into memory (content/small.c). For the biggest town that takes some minutes, once.
#include "around.h"
#include "faraway.h"
#include "packed.h"
#include "pictures.h"
#include "../content/album.h"
#include "../content/small.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t text, end, whole; } Name;                          // the game's name of a file
enum { EVERY = 6, LOOK_UPS = 8, WISHES = 24, LATER_MS = 6000, REST_MS = 3 };
#define AROUND 1.35f                             // from the middle of the picture, in parts of the way from corner to corner. (Up to 0.7 everything is awake)
#define AHEAD 12.0f                              // and shifted by as much as the map moves in so many looks

// ---- which pages are wanted --------------------------------------------------------------------------------------------------------
static struct { int page[WISHES], n; } g_wish;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static uint64_t key_of(const Name *n) { return album_name(packed_text(n->text), packed_text(n->end)); }
static float g_how_far[ALBUM_PAGES];             // the nearest building with a picture in it. 0: none is near
static int nearer(const void *a, const void *b) {
    const float x = g_how_far[*(const uint16_t *)a], y = g_how_far[*(const uint16_t *)b];
    return x < y ? -1 : x > y;
}
static bool look(void) {                         // true: there is something for the thread to do
    static float was_x, was_z;
    static uint16_t near[ALBUM_PAGES];
    static unsigned looks;
    FarawayAll all;
    if (!faraway_all(&all)) return false;
    const float moved_x = all.x - was_x, moved_z = all.z - was_z;
    const bool jumped = fabsf(moved_x) + fabsf(moved_z) > all.whole / 4;
    const float x = all.x + (jumped ? 0 : moved_x * AHEAD), z = all.z + (jumped ? 0 : moved_z * AHEAD), most = all.whole * AROUND;
    was_x = all.x;
    was_z = all.z;
    looks++;
    int pages = 0;
    for (int i = 0; i < all.n; i++) {
        const float dx = fabsf(all.stand[i].x - x), dz = fabsf(all.stand[i].z - z);
        if (dx > most || dz > most) continue;
        if (!all.album[i]) {                     // (not looked up yet, or not in it: now and then once more)
            const Name *name = ((unsigned)i + looks) % LOOK_UPS ? NULL : faraway_picture(i);
            const int p = name && name->text ? album_find(key_of(name)) : -1;
            if (p < 0) continue;
            all.album[i] = (uint16_t)(album_picture(p).at / ALBUM_PAGE + 1);
        }
        const int page = all.album[i] - 1;
        const float far = dx * dx + dz * dz + 1;
        if (g_how_far[page] <= 0) near[pages++] = (uint16_t)page;
        if (g_how_far[page] <= 0 || far < g_how_far[page]) g_how_far[page] = far;
    }
    qsort(near, (size_t)pages, sizeof *near, nearer);
    int wish[WISHES], n = 0;
    const int room = album_room();               // (no more than fit, or one would throw out the other)
    for (int k = pages < room ? pages : room; k-- > 0; ) album_use(near[k]);                                 // the nearest is the last to go
    for (int k = 0; k < pages && k < room && n < WISHES; k++) if (!album_has(near[k])) wish[n++] = near[k];
    for (int k = 0; k < pages; k++) g_how_far[near[k]] = 0;
    pthread_mutex_lock(&g_lock);
    memcpy(g_wish.page, wish, (size_t)n * sizeof *wish);
    g_wish.n = n;
    pthread_mutex_unlock(&g_lock);
    return n > 0;
}
static bool bring_one(void) {                    // (the thread's)
    pthread_mutex_lock(&g_lock);
    const int page = g_wish.n ? g_wish.page[0] : -1;
    if (g_wish.n) memmove(g_wish.page, g_wish.page + 1, (size_t)--g_wish.n * sizeof *g_wish.page);
    pthread_mutex_unlock(&g_lock);
    if (page < 0) return false;
    if (!album_has(page)) album_fetch(page);
    return true;
}

// ---- what isn't in the file yet -----------------------------------------------------------------------------------------------------
typedef struct { uint32_t place; Name name; } Missing;
static struct { Missing *all; int n, at, put; bool in_order; uint64_t begun; } g_missing;                      // (the thread's, once it is there)
static Missing *g_handed;                        // from the frame to the thread
static int g_handed_n;

static uint32_t spread(uint32_t v) { v &= 0xffff; v = (v | v << 8) & 0x00ff00ff; v = (v | v << 4) & 0x0f0f0f0f; v = (v | v << 2) & 0x33333333; return (v | v << 1) & 0x55555555; }
static uint32_t place_of(const Stand *s) {       // places close to each other have numbers close to each other
    const float x = (s->x + 16384) / 128, z = (s->z + 16384) / 128;
    return spread((uint32_t)(x < 0 ? 0 : x)) | spread((uint32_t)(z < 0 ? 0 : z)) << 1;
}
static void list_all(void) {                     // once for each town
    static const void *of;
    static uint64_t since;
    FarawayAll all;
    if (!faraway_all(&all) || all.of == of) return;
    if (!since) since = plat_ms();
    if (plat_ms() - since < LATER_MS || __atomic_load_n(&g_handed, __ATOMIC_ACQUIRE)) return;
    since = 0;
    of = all.of;
    Missing *m = malloc((size_t)(all.n + 1) * sizeof *m);
    if (!m) return;
    int n = 0;
    for (int i = 0; i < all.n; i++) {
        const Name *name = faraway_picture(i);
        if (name && name->text) m[n++] = (Missing){ place_of(&all.stand[i]), *name };
    }
    g_handed_n = n;
    __atomic_store_n(&g_handed, m, __ATOMIC_RELEASE);
}
static int by_place(const void *a, const void *b) {
    const Missing *x = a, *y = b;
    return x->place < y->place ? -1 : x->place > y->place ? 1 : x->name.text < y->name.text ? -1 : x->name.text > y->name.text;
}
static bool put_one(void) {                      // (the thread's)
    if (!g_missing.all) {
        g_missing.all = __atomic_load_n(&g_handed, __ATOMIC_ACQUIRE);
        if (!g_missing.all) return false;
        g_missing.n = g_handed_n;
        g_missing.at = g_missing.put = 0;
        g_missing.begun = plat_ms();
        qsort(g_missing.all, (size_t)g_missing.n, sizeof *g_missing.all, by_place);
    }
    while (g_missing.at < g_missing.n) {
        const Name *name = &g_missing.all[g_missing.at++].name;
        const uint64_t key = key_of(name);
        if (album_find(key) >= 0 && (small_has(key) || small_is_full())) continue;
        if (pictures_prepare(name)) g_missing.put++;
        plat_sleep_ms(REST_MS);
        return true;
    }
    album_write();
    const SmallCount small = small_count();
    LOGI("album", "all buildings of the town are in it now: %d pictures more, in %u s; %d small ones (%d KB)", g_missing.put, (unsigned)((plat_ms() - g_missing.begun) / 1000), small.pictures, small.kb);
    free(g_missing.all);
    g_missing.all = NULL;
    __atomic_store_n(&g_handed, NULL, __ATOMIC_RELEASE);
    return false;
}

static bool idle(void) { return small_load() || bring_one() || put_one(); }
void around_new_turn(void) {
    static unsigned turns;
    if (++turns % EVERY) return;
    list_all();
    if (look() || __atomic_load_n(&g_handed, __ATOMIC_RELAXED)) pictures_wake();
}
void around_apply(void) { pictures_when_idle(idle); }
