// The buildings that are far from what is on the screen.
//
// In every frame the game goes through all buildings of the town: is it near what is seen? Is it in the picture? Is its job done? Each is a
// kilobyte in another place, and in a town with 7,861 of them that alone takes a Vita 80 ms a frame. A few hundred are near; the others are
// asleep, without a picture. (Near is the game's own word for it: closer to the middle than one corner of the screen is to the other.)
//
// Here the places of all are kept side by side, so it is known at once who is near. Those get their turn in every frame, as always, and so do those
// that have just been. The others get theirs in every eighth, with all the time that has gone by since. And the list of what is drawn is made of
// those that are awake; the game looked for them among all.
// Near is a circle seven times as big as the screen. Of those in it, the ones outside the picture are looked at in every frame, but get their turn in
// every fourth.
// (bench/run.sh with CHECK_ORDER=1 lets the game look at all of them after every frame, and compares.)
//
// And their shapes. When a building is drawn for the first time, the game makes a shape of all the pictures of its animation, some 30 KB of graphics
// memory; each building has its own. When it goes to sleep it gives its picture back, but keeps the shape for good. After a walk over the
// biggest town these were 130 MB, more than a Vita has left for them. So when there are many, those far away give theirs back as well, in the
// way the game does it when a building changes its looks. It makes them again when they come into view, as the first time.
#include "faraway.h"
#include "groups.h"
#include "order.h"
#include "shapes.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/memory.h"
#include "../platform/platform.h"
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct Building Building;
#define FIELD(b, at, type) (*(type *)(void *)((char *)(b) + (at)))
enum { BOX = 224, FLAGS = 280, DISTANCE = 376, ASLEEP = 0x80, DO_TURN = 12, TURNS = 8, SHAPE = 28, IN_PICTURE = 0x1000000, TURNS_NEAR = 4 };
typedef struct { const uintptr_t *functions; void ***blocks; uint32_t room; Places list; uint32_t a[12]; } Sorter;                  // (order.c: Order, from `blocks` on)
typedef struct { uint32_t a[183]; Sorter *all; } Land;
_Static_assert(offsetof(Land, all) == 732, "the game's layout");

typedef struct { Building *b; float x, z, waited; bool near, awake, always; } One;   // always: the game counts it as near wherever it stands
static struct {
    One *one, *before;                           // (how it was before the list changed)
    int n, room;
    const Land *of;                              // whose; NULL: they have to be read again
    void **begin, **end;
    uint32_t changes;
} g_all;
static struct { void **it, ***blocks; int room; } g_awake;

static void (*g_look)(Building *b);              // how far is it, is it in the picture? Wakes it or lets it sleep
static void (*g_link)(Land *l);                  // makes the list of what is drawn
static const float *(*g_middle)(void);           // of what is seen: x and z
static uint32_t (*g_near)(void);                 // as far away as that is still near, squared (a float)
static const uint8_t *g_other_measure;           // not 0: the game measures in another way just now

static const uint32_t *g_shapes;                 // what all shapes take together, in bytes: the game counts them itself
static void *(*g_animation)(Building *b);        // its main one, or NULL. In it at SHAPE: the shape, or NULL
static void (*g_give_back)(void *animation);     // the shape

static bool g_outside;                           // the building whose turn it is isn't in the picture
bool faraway_turns_outside(void) { return g_outside; }

static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
static uint32_t as_bits(float f) { uint32_t bits; memcpy(&bits, &f, sizeof bits); return bits; }
static void turn(Building *b, uint32_t seconds) { (*(void (***)(Building *, uint32_t))(void *)b)[DO_TURN](b, seconds); }

static bool is_same(const Land *l) {
    const Places *p = &l->all->list;
    return g_all.of == l && g_all.begin == p->begin.at && g_all.end == p->end.at && g_all.changes == *order_changes();
}
// Reads the list again. A building that was there before is a few places further on at most; one that isn't found gets its turn at once
static bool read_all(const Land *l) {
    const Places *p = &l->all->list;
    const int n = places_count(p), had = g_all.n;
    if (n > g_all.room) {
        const int room = n + n / 4;
        One *one = realloc(g_all.one, (size_t)room * sizeof *one);
        if (one) g_all.one = one;
        One *before = realloc(g_all.before, (size_t)room * sizeof *before);
        if (before) g_all.before = before;
        if (!one || !before) return false;
        g_all.room = room;
    }
    One *old = g_all.one;
    g_all.one = g_all.before;
    g_all.before = old;
    void **at = p->begin.at, **last = p->begin.last, ***block = p->begin.block;
    for (int i = 0, k = 0; i < n; i++) {
        int j = k;
        while (j < had && j < k + 64 && old[j].b != *at) j++;
        const bool known = j < had && j < k + 64;
        g_all.one[i] = known ? old[j] : (One){ .b = *at, .always = true };
        if (known) k = j + 1;
        if (++at == last) { at = *++block; last = at + BLOCK; }
    }
    g_all.n = n;
    g_all.of = l;
    g_all.begin = p->begin.at;
    g_all.end = p->end.at;
    g_all.changes = *order_changes();
    return true;
}

// As the game does it: all from number `i` on
static void all_from(const Land *l, int i, uint32_t seconds) {
    const Places *p = &l->all->list;
    for (; i < places_count(p); i++) {
        const int place = i + (int)(p->begin.at - p->begin.first);
        Building *b = p->begin.block[place / BLOCK][place % BLOCK];
        g_look(b);
        turn(b, seconds);
    }
}

static void turn_all(Land *l, uint32_t seconds) {
    static uint32_t frame;
    frame++;
    if (!is_same(l) && !read_all(l)) { all_from(l, 0, seconds); return; }

    const float near2 = as_float(g_near());
    const bool other = *g_other_measure != 0;
    const uint32_t most = (uint32_t)(spare_is_short() ? SHAPES_LEAST_MB : SHAPES_MB) << 20;
    for (int i = 0; i < g_all.n; i++) {
        One *o = &g_all.one[i];
        const float *middle = g_middle();
        const float dx = middle[0] - o->x, dz = middle[1] - o->z;
        const bool near = dx * dx + dz * dz <= near2 || o->always || other;
        o->waited += as_float(seconds);
        if (!near && !o->near && (uint32_t)i % TURNS != frame % TURNS) continue;
        Building *b = o->b;
        g_look(b);
        if (near && o->near && o->awake && !o->always && !other && (FIELD(b, FLAGS, uint32_t) & (IN_PICTURE | ASLEEP)) == 0 && (uint32_t)i % TURNS_NEAR != frame % TURNS_NEAR) continue;
        const uint32_t waited = as_bits(o->waited);
        o->waited = 0;
        g_outside = !(FIELD(b, FLAGS, uint32_t) & IN_PICTURE) && !other;
        turn(b, waited);
        g_outside = false;
        if (!is_same(l)) { g_all.of = NULL; all_from(l, i + 1, seconds); return; }                      // (one came or went)
        const float *box = &FIELD(b, BOX, const float), distance = FIELD(b, DISTANCE, float);
        o->x = (box[0] + box[3]) * 0.5f;
        o->z = (box[2] + box[5]) * 0.5f;
        const float ex = middle[0] - o->x, ez = middle[1] - o->z, ours = ex * ex + ez * ez;
        o->always = !(distance - ours < 1 + ours / 64 && ours - distance < 1 + ours / 64) && !other;
        o->near = near;
        o->awake = !(FIELD(b, FLAGS, uint32_t) & ASLEEP);
        if (!o->awake && *g_shapes + shapes_shared_bytes() > most) {
            void *a = g_animation(b);
            if (a && FIELD(a, SHAPE, void *)) g_give_back(a);
        }
    }
}

bool faraway_place(float x, float z) {
    if (!g_middle || !g_near || *g_other_measure) return false;
    const float *middle = g_middle(), dx = middle[0] - x, dz = middle[1] - z;
    return dx * dx + dz * dz > as_float(g_near()) * 0.4f;
}
bool faraway_building(int i, float *x, float *z) {
    if (!g_all.of || i < 0 || i >= g_all.n) return false;
    *x = g_all.one[i].x;
    *z = g_all.one[i].z;
    return true;
}

static void link_awake(Land *l) {
    static Sorter part;
    int n = 0;
    if (!is_same(l)) { g_link(l); return; }
    if (g_all.n + BLOCK > g_awake.room) {
        const int room = (g_all.n + 2 * BLOCK) / BLOCK * BLOCK;
        free(g_awake.it); free(g_awake.blocks);
        g_awake.it = malloc((size_t)room * sizeof *g_awake.it);
        g_awake.blocks = malloc((size_t)(room / BLOCK) * sizeof *g_awake.blocks);
        g_awake.room = g_awake.it && g_awake.blocks ? room : 0;
        if (!g_awake.room) { g_link(l); return; }
        for (int i = 0; i < room / BLOCK; i++) g_awake.blocks[i] = g_awake.it + i * BLOCK;
    }
    for (int i = 0; i < g_all.n; i++) if (g_all.one[i].awake) g_awake.it[n++] = g_all.one[i].b;
    Sorter *all = l->all;
    part = *all;
    void ***end = &g_awake.blocks[n / BLOCK];
    part.list.begin = (Place){ g_awake.it, g_awake.it, g_awake.it + BLOCK, g_awake.blocks };
    part.list.end = (Place){ g_awake.it + n, *end, *end + BLOCK, end };
    l->all = &part;
    g_link(l);
    l->all = all;
}

#define LOOP 0x1001a40u                          // in the game's turn of the town: r4 the land, r8 the time, then a loop over all buildings
#define AFTER 0x1001ac4u
#define LOOK 0x10ad0ccu
#define LINK 0x1005e30u
#define MIDDLE 0x461db8u
#define NEAR 0x461ed4u
#define OTHER_MEASURE 0x1a53410u
#define SHAPES 0x1a5755cu
#define ANIMATION 0x1022c54u
#define GIVE_BACK 0x1349780u
static const struct { uint32_t at, code[6]; } g_places[] = {
    { LOOP, { 0xe59d1008u, 0xe59d0018u, 0xe1500001u, 0x0a00001cu, 0xe5900000u, 0xeb02ad9cu } },
    { LOOK, { 0xe92d48f0u, 0xe28db010u, 0xed2d8b06u, 0xe1a04000u, 0xebced37cu, 0xe1a06000u } },
    { LINK, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b10u, 0xe24dd0d0u, 0xe59012dcu } },
    { ANIMATION, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe5900000u, 0xe5901058u, 0xe1a00004u } },
    { GIVE_BACK, { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe5900000u, 0xe3a01002u, 0xe5902034u } },
};
void faraway_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "all buildings get their turn in every frame: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    g_look = (void (*)(Building *))(m->base + LOOK);
    g_middle = (const float *(*)(void))(m->base + MIDDLE);
    g_near = (uint32_t (*)(void))(m->base + NEAR);
    g_other_measure = (const uint8_t *)(m->base + OTHER_MEASURE);
    g_shapes = (const uint32_t *)(m->base + SHAPES);
    g_animation = (void *(*)(Building *))(m->base + ANIMATION);
    g_give_back = (void (*)(void *))(m->base + GIVE_BACK);
    g_link = (void (*)(Land *))so_hook_keep(m->base + LINK, (void *)link_awake);
    if (!g_link) return;
    const uint32_t code[6] = { 0xe1a00004u /* mov r0, r4 */, 0xe1a01008u /* mov r1, r8 */, 0xe59fc004u /* ldr ip, [pc, #4] */, 0xe12fff3cu /* blx ip */,
                               0xea000000u | ((AFTER - (LOOP + 16) - 8) >> 2), (uint32_t)(uintptr_t)turn_all };
    plat_code_write((void *)(m->base + LOOP), code, sizeof code);
    plat_flush_code((void *)(m->base + LOOP), sizeof code);
    LOGI("patch", "buildings far away get their turn now and then");
}
