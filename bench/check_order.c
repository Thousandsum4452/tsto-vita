// CHECK_ORDER=1: does our way to keep the buildings in their drawing order (src/game/order.c) give the same list as the game's?
// Each time a building goes in, the game's own code does it first, with a copy of the list, then ours with the list itself; then every place in
// both is compared. That takes a while in a big town. What a building's places are depends on where it stands, so doing it twice changes nothing.
// And are the buildings of a kind, or the one with a number, those that going through all of them finds (src/game/buildings.c)?
// Do buildings that share corners want them the same way round (src/game/shapes.c)?
// Those far away only get their turn now and then (src/game/faraway.c): does the game's own look at all of them, after every frame, find one that
// should be drawn and isn't, or the other way round? Is every one that is awake and in the picture in the list of what is drawn?
#include "check_order.h"
#include "../src/game/order.h"
#include "../src/game/roads.h"
#include "../src/game/shapes.h"
#include "../src/loader/so_loader.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BLOCK = 64 };
typedef struct { void **at, **first, **last, ***block; } Place;
struct Order { void ***blocks; uint32_t room; Place begin, end; };
typedef int (*Insert)(Order *o, void *building, int depth, int *counter);
typedef void *(*Get)(uint32_t size, const char *name, int a, int b, const char *file, int line);
typedef void (*GiveBack)(void *p);

static Insert g_ours;
static Get g_get;
static GiveBack g_give_back;
static bool g_games;                             // the game's own code is at work (it calls itself)

static int count_of(const Order *o) {
    return (int)(o->end.block - o->begin.block - 1) * BLOCK + (int)(o->end.at - o->end.first) + (int)(o->begin.last - o->begin.at);
}
static void *get(uint32_t n) { return g_get(n, NULL, 0, 0, NULL, 0); }

static Order copy_of(const Order *o) {
    Order c = { get(o->room * 4), o->room, o->begin, o->end };
    memset(c.blocks, 0, o->room * 4);
    for (void ***b = o->begin.block; b <= o->end.block; b++) c.blocks[b - o->blocks] = memcpy(get(BLOCK * 4), *b, BLOCK * 4);
    for (int i = 0; i < 2; i++) {
        Place *p = i ? &c.end : &c.begin;
        const Place *q = i ? &o->end : &o->begin;
        p->block = c.blocks + (q->block - o->blocks);
        p->first = *p->block;
        p->last = p->first + BLOCK;
        p->at = p->first + (q->at - q->first);
    }
    return c;
}
static void drop(Order *c) {
    for (void ***b = c->begin.block; b <= c->end.block; b++) g_give_back(*b);
    g_give_back(c->blocks);
}
static void *at_index(const Order *o, int i) { i += (int)(o->begin.at - o->begin.first); return o->begin.block[i / BLOCK][i % BLOCK]; }

static int both(Order *o, void *building, int depth, int *counter) {
    static unsigned times, different, before;
    if (g_games) return order_slowly(o, building, depth, counter);
    Order c = copy_of(o);
    int counted = *counter;
    g_games = true;
    const int theirs = order_slowly(&c, building, depth, &counted);
    g_games = false;
    const int ours = g_ours(o, building, depth, counter), n = count_of(o);
    int wrong = n != count_of(&c) ? -2 : theirs != ours || counted != *counter ? -3 : -1;
    for (int i = 0; wrong == -1 && i < n; i++) if (at_index(o, i) != at_index(&c, i)) wrong = i;
    times++;
    if (wrong != -1 && different++ < 20)
        printf("check_order: PROBLEM the %u. time, %d buildings: %s %d (answers %d and %d, counted %d and %d)\n", times, n,
               wrong == -2 ? "another number of them" : wrong == -3 ? "another answer" : "another one at", wrong, theirs, ours, counted, *counter);
    if (times - before >= 1000 || (wrong != -1 && different < 20)) {
        before = times;
        printf("check_order: %u buildings put in, %u times the lists were different; %d in it now\n", times, different, n);
        fflush(stdout);
    }
    drop(&c);
    return ours;
}

// ---- buildings.c ------------------------------------------------------------------------------------------------------------------
typedef struct { uintptr_t *functions; Order list; } Sorter;
typedef struct { uint32_t a[183]; Sorter *all; } Land;
#define FIELD(b, at, type) (*(const type *)(const void *)((const char *)(b) + (at)))
static struct { unsigned kinds, lists, numbers, wrong; } g_found;
static void (*g_list_kind)(Land *l, uintptr_t kind, Order *out, int least, int flags);
static void *(*g_of_kind)(Land *l, uintptr_t kind), *(*g_by_number)(Land *l, uintptr_t number);
static void told(const char *what, uintptr_t key) { if (g_found.wrong++ < 20) printf("check_order: PROBLEM %s %#x\n", what, (unsigned)key); fflush(stdout); }
static bool stands(const void *b) { return !(FIELD(b, 281, uint8_t) & 2) && !(FIELD(b, 52, uint8_t) & 1); }

static void list_kind(Land *l, uintptr_t kind, Order *out, int least, int flags) {
    int at = count_of(out);
    g_list_kind(l, kind, out, least, flags);
    const Order *all = &l->all->list;
    for (int i = 0, n = count_of(all); i < n; i++) {
        void *b = at_index(all, i);
        if (!b || FIELD(b, 300, uintptr_t) != kind || FIELD(b, 392, int32_t) < least || (flags && (FIELD(b, 52, int32_t) & flags) == flags)) continue;
        if (at >= count_of(out) || at_index(out, at++) != b) { told("a building is missing in the list of kind", kind); return; }
    }
    if (at != count_of(out)) told("too many in the list of kind", kind);
    g_found.lists++;
}
static void *of_kind(Land *l, uintptr_t kind) {
    void ***v = g_of_kind(l, kind);              // (a vector; one that was there before may be older than the list)
    const Order *all = &l->all->list;
    int wanted = 0;
    for (int i = 0, n = count_of(all); i < n; i++) { void *b = at_index(all, i); wanted += b && FIELD(b, 300, uintptr_t) == kind && stands(b); }
    if (v[1] - v[0] != wanted) told("another number in the game's list of kind", kind);
    g_found.kinds++;
    return v;
}
static void *by_number(Land *l, uintptr_t number) {
    void *found = g_by_number(l, number), *b = NULL;
    const Order *all = &l->all->list;
    for (int i = 0, n = count_of(all); i < n && (!b || b != found); i++) {
        void *k = at_index(all, i);
        if (k && (*(uintptr_t (***)(void *))k)[23](k) == number && stands(k) && (!b || k == found)) b = k;
    }
    if (b != found) told("another building has the number", number);
    if (++g_found.numbers % 1000 == 0) printf("check_order: %u lists of a kind, %u kinds, %u numbers, %u wrong\n", g_found.lists, g_found.kinds, g_found.numbers, g_found.wrong);
    return found;
}

// How many of a kind there are, in the town and in store (src/game/checks.c), counted once more
typedef struct { uint32_t a[28]; Place store, store_end; } Stored;
static int (*g_count_kind)(Land *l, uintptr_t kind, void *skin, int least, int enough, int most);
static void *(*g_skin_of)(void *thing);
static int count_kind(Land *l, uintptr_t kind, void *skin, int least, int enough, int most) {
    static unsigned times;
    const int found = g_count_kind(l, kind, skin, least, enough, most);
    int n = 0;
    void ***v = g_of_kind(l, kind);
    for (void **p = v[0]; p != v[1] && n < enough; p++)
        if (*p && FIELD(*p, 392, int32_t) >= least && FIELD(*p, 392, int32_t) <= most && stands(*p) && (!skin || (*(void *(***)(void *))*p)[78](*p) == skin)) n++;
    const Order store = { NULL, 0, ((const Stored *)(const void *)l)->store, ((const Stored *)(const void *)l)->store_end };
    for (int i = 0, all = count_of(&store); i < all && n < enough; i++) {
        void *t = at_index(&store, i);
        if (t && FIELD(t, 12, uintptr_t) == kind && FIELD(t, 32, int32_t) >= least && FIELD(t, 32, int32_t) <= most && (!skin || g_skin_of(t) == skin)) n++;
    }
    if (n != found) told("another count of kind", kind);
    if (++times % 10000 == 0) printf("check_order: %u counts, %d things in store\n", times, count_of(&store));
    return found;
}

// ---- faraway.c --------------------------------------------------------------------------------------------------------------------
enum { ASLEEP = 0x80, IN_PICTURE = 0x1000000, HOUSES = 1 << 15 };
static void (*g_turns)(Land *l, uint32_t seconds), (*g_look)(void *b), (*g_link)(Land *l), (*g_turn)(void *b, uint32_t seconds);
static struct { void *b; double had; } g_house[HOUSES];                      // the time each building got in all
static double g_time;
static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
static void turn(void *b, uint32_t seconds) {
    uint32_t i = ((uint32_t)(uintptr_t)b >> 3) * 0x9e3779b1u >> 17;
    while (g_house[i].b && g_house[i].b != b) i = (i + 1) % HOUSES;
    if (!g_house[i].b) { g_house[i].b = b; g_house[i].had = g_time; }
    g_house[i].had += (double)as_float(seconds);
    g_turn(b, seconds);
}
static void turns(Land *l, uint32_t seconds) {
    static unsigned frames, changed;
    const Order *all = &l->all->list;
    g_turns(l, seconds);
    g_time += (double)as_float(seconds);
    double least = 0, most = 0;
    for (int i = 0, n = count_of(all); i < n; i++) {
        void *b = at_index(all, i);
        const uint32_t before = FIELD(b, 280, uint32_t);
        g_look(b);
        const uint32_t now = FIELD(b, 280, uint32_t);
        const bool was = !(before & ASLEEP) && (before & IN_PICTURE), is = !(now & ASLEEP) && (now & IN_PICTURE);
        if (was != is) {                         // (what isn't in the picture may be asleep or awake: it isn't drawn)
            if (changed++ < 20) printf("check_order: PROBLEM building %d in frame %u: %s%s, and should be %s%s\n", i, frames, before & ASLEEP ? "asleep" : "awake",
                                       before & IN_PICTURE ? ", in the picture" : "", now & ASLEEP ? "asleep" : "awake", now & IN_PICTURE ? ", in the picture" : "");
        }
        uint32_t k = ((uint32_t)(uintptr_t)b >> 3) * 0x9e3779b1u >> 17;
        while (g_house[k].b && g_house[k].b != b) k = (k + 1) % HOUSES;
        const double lacks = g_house[k].b ? g_time - g_house[k].had : 0;
        if (lacks < least) least = lacks;
        if (lacks > most) most = lacks;
    }
    if (++frames % 200 == 0)
        printf("check_order: %u frames, %d buildings, %u times another state; of %.2f s a building lacks %.2f to %.2f\n", frames, count_of(all), changed, g_time, least, most);
}
static int by_address(const void *a, const void *b) { const uintptr_t x = *(const uintptr_t *)a, y = *(const uintptr_t *)b; return x < y ? -1 : x > y; }
static void link_all(Land *l) {
    static void *drawn[20000];
    static unsigned frames;
    g_link(l);
    int n = 0, awake = 0;
    for (void *b = FIELD(l, 720, void *); b && n < 20000; b = FIELD(b, 44, void *)) drawn[n++] = b;
    qsort(drawn, (size_t)n, sizeof *drawn, by_address);
    const Order *all = &l->all->list;
    for (int i = 0, m = count_of(all); i < m; i++) {
        void *b = at_index(all, i);
        if ((FIELD(b, 280, uint32_t) & (ASLEEP | IN_PICTURE)) != IN_PICTURE) continue;
        awake++;
        if (!bsearch(&b, drawn, (size_t)n, sizeof *drawn, by_address)) told("in the picture but not drawn: a building of the kind", (uintptr_t)FIELD(FIELD(b, 300, void *), 36, uint32_t)), g_found.wrong < 20 ? (void)printf("  state %u, flags %#x, held by %p\n", (unsigned)FIELD(b, 392, uint32_t), (unsigned)FIELD(b, 280, uint32_t), FIELD(b, 292, void *)) : (void)0;
    }
    if (++frames % 200 == 0) printf("check_order: %d drawn, %d of them buildings in the picture\n", n, awake);
}

// ---- roads.c -------------------------------------------------------------------------------------------------------------------------
// Only what changed on the ten road maps is made anew. Is it the same as when all is?
static void check_roads(bool begin) {
    static uint32_t ours;
    static unsigned times, wrong;
    if (begin) { ours = roads_sum(); return; }
    times++;
    if (roads_sum() != ours) wrong++;
    printf("check_order: road maps made in part %u times, %u of them not what the game makes\n", times, wrong);
}

// ---- shapes.c ----------------------------------------------------------------------------------------------------------------------
// The buildings that share corners: do all of them want them mirrored, or none? The game doesn't look at that itself
static void (*g_share)(void *sprite, int mirrored);
static void share(void *sprite, int mirrored) {
    static struct { void *corners; int mirrored; } seen[HOUSES];
    static unsigned times, shared;
    g_share(sprite, mirrored);
    void *mesh = FIELD(sprite, 28, void *), *corners = mesh ? FIELD(mesh, 88, void *) : NULL;
    if (!corners) return;
    uint32_t i = ((uint32_t)(uintptr_t)corners >> 3) * 0x9e3779b1u >> 17;
    while (seen[i].corners && seen[i].corners != corners) i = (i + 1) % HOUSES;
    if (FIELD(corners, 48, int32_t) > 1) {
        shared++;
        if (seen[i].corners && seen[i].mirrored != mirrored) told("shares corners that are mirrored the other way: sprite", (uintptr_t)sprite);
    }
    seen[i].corners = corners;
    seen[i].mirrored = mirrored;
    if (++times % 100 == 0) printf("check_order: %u shapes, %u with the corners of another; those take %u KB\n", times, shared, (unsigned)(shapes_shared_bytes() >> 10));
}

static void put_in(uintptr_t at, void *fn, void *original) { void *way = so_hook_keep(at, fn); memcpy(original, &way, sizeof way); }
void check_road_maps(void) { roads_check = check_roads; }
void check_order(uintptr_t base) {
    check_road_maps();
    put_in(base + 0x1000978u, (void *)list_kind, &g_list_kind);
    put_in(base + 0xffed78u, (void *)of_kind, &g_of_kind);
    put_in(base + 0xffd3e0u, (void *)by_number, &g_by_number);
    put_in(base + 0x1000740u, (void *)count_kind, &g_count_kind);
    g_skin_of = (void *(*)(void *))(base + 0xd6ebf0u);
    uintptr_t *of_faraway = (uintptr_t *)(base + 0x1001a54u), ours = (uintptr_t)turns;                   // (where faraway.c has put its function)
    if (*(const uint32_t *)(base + 0x1001a40u) == 0xe1a00004u) {
        memcpy(&g_turns, of_faraway, sizeof g_turns);
        g_look = (void (*)(void *))(base + 0x10ad0ccu);
        plat_code_write(of_faraway, &ours, sizeof ours);
        plat_flush_code(of_faraway, sizeof ours);
        put_in(base + 0x1005e30u, (void *)link_all, &g_link);
        put_in(base + 0x10ad468u, (void *)turn, &g_turn);
    } else printf("check_order: the turns of buildings far away are not looked at (pace.c gives them now)\n");
    put_in(base + 0x1347d5cu, (void *)share, &g_share);
    g_get = (Get)(base + 0x11bbd2cu);
    g_give_back = (GiveBack)so_symbol_any("_ZdaPv");
    g_ours = (Insert)so_hook_keep(base + 0xff7c4cu, (void *)both);
}
