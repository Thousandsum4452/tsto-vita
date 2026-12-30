// What the game checks again and again.
//
// Whenever something happens that could unlock something (a quest begins, goes on or ends, a building is finished, a level is
// reached, ...) the game tells everybody who might want to know, and one quest that ends makes a dozen of these events. In a late town one
// tap on "Got it" made 128; the game stood still for 9 seconds on the bench. (Found with bench/run.sh, WHERE=1.)
//
// 1. How many new things are in the shop? The numbers on its button and its tabs. After every such event the game counted them
//    all again: for every building, decoration and character there is, it checked everything that it needs. That was two thirds
//    of the time, for numbers nobody saw. Here an event only says that the numbers are old. They are counted once it has been
//    quiet for a moment, one tab each frame.
// 2. Can this quest begin? All 1800 of them ask that after every event, and go through what they need, one condition after
//    the other, until one isn't met. That is nearly always the same as the last time, so that one is tried first.
// 3. How many of these does the player have? Asked for every condition that wants a building. The game has a list of the buildings of each
//    kind, but what is in store is one long list, and it goes through all of it each time: 150 million things in the two frames that open the
//    biggest town. It gets a list with only that kind (groups.c).
#include "checks.h"
#include "groups.h"
#include "shop.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stddef.h>
#include <string.h>

// ---- 1. the shop's numbers ---------------------------------------------------------------------------------------------------------
#define COUNT_ALL 0xdcc1e4u                      // ObjectInfoManager: int (manager, event, data)
#define COUNT_TAB 0xdcc330u                      // void (manager, tab)
#define COUNT_SUM 0xdcc3c8u                      // void (void): all together, and tells the buttons
#define MANAGER 0x1a4820cu
enum { QUIET_MS = 250, LATEST_MS = 2000 };
typedef struct { uint32_t a[8]; uint32_t *tabs, *tabs_end; } Manager;
_Static_assert(offsetof(Manager, tabs) == 32, "the game's layout");

static uintptr_t g_base;
static Groups g_stored;                          // (3.)
static const Manager *g_manager;                 // whose numbers are old; NULL: none
static uint64_t g_first, g_last;                 // the first event since they were counted, and the last
static int g_tab;
static bool g_again;                             // an event came while they were counted

static int count_all(Manager *m, int event, void *data) {
    (void)event; (void)data;
    g_last = plat_ms();
    if (!g_manager) { g_first = g_last; g_tab = 0; g_again = false; } else if (g_tab) g_again = true;
    g_manager = m;
    return 0;
}

void checks_new_frame(void) {
    groups_new_frame(&g_stored);
    if (!g_manager) return;
    uint64_t now = plat_ms();
    if (!g_tab && now - g_last < QUIET_MS && now - g_first < LATEST_MS) return;
    if (*(Manager **)(g_base + MANAGER) != g_manager) { g_manager = NULL; return; }                 // (the town was left)
    shop_counting(true, !g_tab);
    if (g_tab < g_manager->tabs_end - g_manager->tabs) {
        ((void (*)(const Manager *, int))(g_base + COUNT_TAB))(g_manager, g_tab++);
        shop_counting(false, false);
        return;
    }
    ((void (*)(void))(g_base + COUNT_SUM))();
    shop_counting(false, false);
    g_tab = 0;
    g_first = g_last = now;
    if (!g_again) g_manager = NULL;
    g_again = false;
}

// ---- 2. can it begin? ---------------------------------------------------------------------------------------------------------------
#define ALL_MET 0xe1a48cu                        // bool (vector<Condition *> *)
#define ALL_MET_IF_ANY 0xe1a3b0u                 // the same; no list at all is fine too
typedef struct Condition { const uintptr_t *functions; uint32_t a[3]; uint8_t negated; } Condition;
_Static_assert(offsetof(Condition, negated) == 16, "the game's layout");
enum { DO_MET = 14, LISTS = 4096 };              // its place in the table of functions; lists remembered
typedef struct { const Condition *const *first, *const *last; } Conditions;
static struct { const Condition *const *first; uint32_t failed; } g_failed[LISTS];

static bool met(const Condition *c) { return (((int (*)(const Condition *))c->functions[DO_MET])(c) ^ (c->negated != 0)) & 0xff; }
static int all_met(const Conditions *all) {
    const uint32_t n = (uint32_t)(all->last - all->first), row = ((uint32_t)(uintptr_t)all->first >> 3) * 2654435761u >> 20;
    const bool remembered = g_failed[row].first == all->first && g_failed[row].failed < n;
    if (remembered && !met(all->first[g_failed[row].failed])) return 0;
    for (uint32_t i = 0; i < n; i++) {
        if (met(all->first[i])) continue;
        g_failed[row].first = all->first;
        g_failed[row].failed = i;
        return 0;
    }
    return 1;
}
static int all_met_if_any(const Conditions *all) { return !all || all_met(all); }

// ---- 3. what is in store ------------------------------------------------------------------------------------------------------------
#define COUNT_KIND 0x1000740u                    // int (land, kind, skin or NULL, least state, enough, most state): in the town, then in store
#define COUNT_KINDS 0x1000594u                   // int (land, kinds, least state, enough, most state): the same for a list of kinds
typedef struct { uint32_t a[3]; uint32_t kind; } Thing;
typedef struct { uint32_t a[28]; Places store; } Land;
typedef struct { uint32_t a; const uint32_t *first, *last; } Kinds;
_Static_assert(offsetof(Land, store) == 112, "the game's layout");
typedef int (*CountKind)(Land *l, uint32_t kind, void *skin, int least, int enough, int most);
typedef int (*CountKinds)(Land *l, const Kinds *kinds, int least, int enough, int most);
static CountKind g_count_kind;
static CountKinds g_count_kinds;
static uintptr_t kind_of(void *thing) { return ((const Thing *)thing)->kind; }

static int count_kind(Land *l, uint32_t kind, void *skin, int least, int enough, int most) {
    const Places all = l->store;
    groups_only(&g_stored, &all, 0, kind_of, kind, &l->store);
    const int n = g_count_kind(l, kind, skin, least, enough, most);
    l->store = all;
    return n;
}
// (With several kinds only when none is in store: then the game gets an empty list)
static int count_kinds(Land *l, const Kinds *kinds, int least, int enough, int most) {
    const Places all = l->store;
    Places one = all;
    bool none = kinds != NULL;
    for (const uint32_t *k = kinds ? kinds->first : NULL; none && k != kinds->last; k++) none = groups_only(&g_stored, &all, 0, kind_of, *k, &one) && one.begin.at == one.end.at;
    if (none) l->store.begin = l->store.end;
    const int n = g_count_kinds(l, kinds, least, enough, most);
    l->store = all;
    return n;
}

typedef struct { uint32_t at, code[3]; } Code;
static bool same(const SoModule *m, const Code *p, int n) {
    for (int i = 0; i < n; i++) if (memcmp((const void *)(m->base + p[i].at), p[i].code, sizeof p[i].code)) return false;
    return true;
}
void checks_apply(const SoModule *m) {
    static const Code counts[] = { { COUNT_ALL, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u } }, { COUNT_TAB, { 0xe92d48f0u, 0xe28db010u, 0xe24dd020u } },
                                    { COUNT_SUM, { 0xe92d4800u, 0xe1a0b00du, 0xe24dd008u } } };
    static const Code conditions[] = { { ALL_MET, { 0xe92d48f0u, 0xe28db010u, 0xe24dd010u } }, { ALL_MET_IF_ANY, { 0xe92d48f0u, 0xe28db010u, 0xe24dd010u } }, { 0xdf925cu, { 0xe92d4830u, 0xe28db008u, 0xe1a04000u } } };
    static const Code store[] = { { COUNT_KIND, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu } }, { COUNT_KINDS, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu } } };
    if (!m) return;
    g_base = m->base;
    const bool known = same(m, counts, 3) && same(m, conditions, 3) && same(m, store, 2);
    if (known) {
        g_count_kind = (CountKind)so_hook_keep(m->base + COUNT_KIND, (void *)count_kind);
        g_count_kinds = (CountKinds)so_hook_keep(m->base + COUNT_KINDS, (void *)count_kinds);
        so_hook_arm(m->base + COUNT_ALL, (void *)count_all);
        so_hook_arm(m->base + ALL_MET, (void *)all_met);
        so_hook_arm(m->base + ALL_MET_IF_ANY, (void *)all_met_if_any);
        LOGI("patch", "quests and the shop are checked faster");
    } else LOGW("patch", "quests and the shop are checked the slow way: the library is not the one it was written for");
}
