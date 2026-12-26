// The buildings of one kind, and one by its number.
//
// "Is there a Krusty Burger, finished and not in store?" The game has a list of the buildings of each kind, but whenever one comes or goes it makes
// them anew, and for each it goes through every building of the town. The same for a building whose number is known, the first time each is asked for:
// 7,861 times in the biggest town. (groups.c)
#include "buildings.h"
#include "faraway.h"
#include "groups.h"
#include "order.h"
#include "../core/log.h"
#include <stddef.h>
#include <string.h>

typedef struct { const uintptr_t *functions; void ***blocks; uint32_t room; Places list; uint32_t a[12]; } Sorter;                  // (order.c: Order, from `blocks` on)
typedef struct Node { struct Node *right, *left, *up; uint32_t color; uintptr_t key; } Node;                                        // std::map
typedef struct { uint32_t less; Node *last, *first, *root; } Map;
typedef struct { uint32_t a[66]; Map by_number; uint32_t b[3]; Map by_kind; uint32_t c[106]; Sorter *all; } Land;
_Static_assert(offsetof(Land, by_number) == 264 && offsetof(Land, by_kind) == 292 && offsetof(Land, all) == 732, "the game's layout");
enum { KIND = 300, WHAT_KIND = 32, DO_NUMBER = 23 };

static bool is_in(const Map *m, uintptr_t key) {
    for (const Node *n = m->root; n; n = n->key < key ? n->right : n->left) if (n->key == key) return true;
    return false;
}
static uintptr_t kind_of(void *b) { return *(const uintptr_t *)(const void *)((const char *)b + KIND); }
static uintptr_t number_of_kind(void *b) { return *(const uintptr_t *)(const void *)((const char *)kind_of(b) + WHAT_KIND); }
static uintptr_t number_of(void *b) { return (*(uintptr_t (***)(void *))b)[DO_NUMBER](b); }

static Groups g_kinds, g_kinds_by_number, g_numbers;
// A list with only those in it, or the whole one
static Sorter *only(Groups *g, const Land *l, uintptr_t key, KeyOf key_of) {
    static Sorter part;
    Places p;
    if (!l->all || !groups_only(g, &l->all->list, *order_changes(), key_of, key, &p)) return l->all;
    part = *l->all;
    part.list = p;
    return &part;
}

typedef void (*ListKind)(Land *l, uintptr_t kind, void *out, int least, int flags);
typedef void *(*Find)(Land *l, uintptr_t key);
static ListKind g_list_kind;                     // puts those of a kind at the end of another list
static void *(*g_one_of_kind)(Land *l, const uintptr_t *kind);
static Find g_of_kind, g_by_number;              // the game's list of a kind; one building
static void list_kind(Land *l, uintptr_t kind, void *out, int least, int flags) {
    Sorter *all = l->all;
    l->all = only(&g_kinds, l, kind, kind_of);
    g_list_kind(l, kind, out, least, flags);
    l->all = all;
}
static void *of_kind(Land *l, uintptr_t kind) {
    Sorter *all = l->all;
    if (!is_in(&l->by_kind, kind)) l->all = only(&g_kinds, l, kind, kind_of);
    void *list = g_of_kind(l, kind);
    l->all = all;
    return list;
}
// "Is there one?" Asked by a condition of a quest every now and then, once: each time through the whole town, 3 ms. Who gets turns anyway knows what kind they are
// (as long as nobody came or went in this frame). When an area is picked up, one after the other goes, and with each the quests ask twenty times more: then the groups know
static void *one_of_kind(Land *l, const uintptr_t *kind) {
    void *b;
    if (faraway_of_kind(l, *kind, &b)) return b;
    Sorter *all = l->all;
    l->all = only(&g_kinds_by_number, l, *kind, number_of_kind);
    b = g_one_of_kind(l, kind);
    l->all = all;
    return b;
}
static void *by_number(Land *l, uintptr_t number) {
    Sorter *all = l->all;
    if (!is_in(&l->by_number, number)) l->all = only(&g_numbers, l, number, number_of);
    void *b = g_by_number(l, number);
    l->all = all;
    return b;
}

void buildings_new_frame(void) {
    groups_new_frame(&g_kinds);
    groups_new_frame(&g_kinds_by_number);
    groups_new_frame(&g_numbers);
}

static const struct { uint32_t at, code[4]; void *fn, *original; } g_places[] = {
    { 0x1000978u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd02cu, 0xe1a06001u }, (void *)list_kind, &g_list_kind },
    { 0xffed78u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd034u, 0xe1a06000u }, (void *)of_kind, &g_of_kind },
    { 0xffd3e0u, { 0xe92d4bf0u, 0xe28db018u, 0xe24dd028u, 0xe1a04001u }, (void *)by_number, &g_by_number },
    { 0xffe0f8u, { 0xe92d4830u, 0xe28db008u, 0xe24dd020u, 0xe1a04001u }, (void *)one_of_kind, &g_one_of_kind },
};
void buildings_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "buildings are looked for the slow way: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) {
        void *original = so_hook_keep(m->base + g_places[i].at, g_places[i].fn);
        if (!original) { LOGW("patch", "buildings: no way to keep %#x", (unsigned)g_places[i].at); return; }
        memcpy(g_places[i].original, &original, sizeof original);
    }
    LOGI("patch", "buildings are found by kind and by number");
}
