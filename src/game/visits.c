// Where somebody with a job goes next.
//
// "Collect metal": he walks to the dump, digs there, and walks to the depot. For "to the dump" the game takes the list of all buildings of the town, shuffles it and
// asks one after the other: can he stand there, where is its door, does a way lead to it, and, last of all, is it a dump? In a town of 9,000 buildings
// this is a third of a second on a Vita for one person, and when no way leads to the only dump there is, he asks again in the town's next turn, for as long as
// his job lasts. Six people with such jobs: two seconds for each picture, and it never ends.
//
// Here the last question comes first: only the buildings of the right kinds are shuffled and asked, and the rest of the questions is the game's.
#include "visits.h"
#include "groups.h"
#include "order.h"
#include "../core/log.h"
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t a[39]; Places all; } Land;                          // all: those one can go to
_Static_assert(offsetof(Land, all) == 156, "the game's layout");
typedef struct { uint32_t a; const uintptr_t *kinds, *end; } Kinds;           // a group of kinds: "any dump"
enum { KIND_OF = 300, FLAGS = 280, IN_PICTURE = 0x1000000 };

static uintptr_t g_base;
typedef void *(*Pick)(void *not_this, const Kinds *of, uint32_t not_on, void *wish, int least, int any_door, int may_be_seen);
static Pick g_pick;
#define CALL(type, at) ((type)(g_base + (at)))
#define LAND ((Land *(*)(void))(g_base + 0xf096fcu))
#define ON_WRONG_GROUND ((int (*)(void *, uint32_t))(g_base + 0x10b36dcu))
#define DOOR_OF ((void (*)(void *, int *, int *, int))(g_base + 0x10b3728u))
#define A_WAY_AT ((int (*)(int, int))(g_base + 0x105fee0u))
#define WISHES (*(void **)(g_base + 0x1a45d6cu))
#define MISSES ((int (*)(void *, void *, void *, int *, int, int))(g_base + 0xd5be38u))

// The buildings of a group of kinds. Found once a frame for each group: several people often want the same
enum { REMEMBERED = 8 };
static struct { const Kinds *of; const uintptr_t *kinds; uint32_t frame, changes; int all; void **it; int n, room; } g_found[REMEMBERED];
static uint32_t g_frame;
void visits_new_frame(void) { g_frame++; }

static bool is_of(const Kinds *g, uintptr_t kind) {
    for (const uintptr_t *k = g->kinds; k != g->end; k++) if (*k == kind) return true;
    return false;
}
static int find(const Kinds *of, const Places *all, void ***it) {              // -1: no memory
    static unsigned next;
    const int count = places_count(all);
    int at = 0;
    for (; at < REMEMBERED; at++)
        if (g_found[at].of == of && g_found[at].kinds == of->kinds && g_found[at].frame == g_frame && g_found[at].changes == *order_changes() && g_found[at].all == count) {
            *it = g_found[at].it;
            return g_found[at].n;
        }
    at = (int)(next++ % REMEMBERED);
    g_found[at].of = NULL;
    int n = 0;
    void ***block = all->begin.block, **p = all->begin.at;
    for (int i = 0; i < count; i++) {
        if (is_of(of, *(const uintptr_t *)(const void *)((const char *)*p + KIND_OF))) {
            if (n == g_found[at].room) {
                const int room = n ? n * 2 : 16;
                void **more = realloc(g_found[at].it, (size_t)room * sizeof *more);
                if (!more) return -1;
                g_found[at].it = more;
                g_found[at].room = room;
            }
            g_found[at].it[n++] = *p;
        }
        if (++p == *block + BLOCK) p = *++block;
    }
    g_found[at].of = of;
    g_found[at].kinds = of->kinds;
    g_found[at].frame = g_frame;
    g_found[at].changes = *order_changes();
    g_found[at].all = count;
    g_found[at].n = n;
    *it = g_found[at].it;
    return n;
}

static void *pick(void *not_this, const Kinds *of, uint32_t not_on, void *wish, int least, int any_door, int may_be_seen) {
    const Land *land = LAND();
    void **it, *asked[256];
    int n = -1;
    if (of && of->kinds != of->end && land && (!wish || WISHES)) n = find(of, &land->all, &it);
    if (n < 0 || n > (int)(sizeof asked / sizeof *asked)) return g_pick(not_this, of, not_on, wish, least, any_door, may_be_seen);      // (that many: one of them will do soon)
    if (n) memcpy(asked, it, (size_t)n * sizeof *asked);
    for (int i = 0; i < n; i++) {                // in any order
        const int k = i + rand() % (n - i);
        void *b = asked[k];
        asked[k] = asked[i];
        int x = 0, y = 0;
        if (b == not_this || ON_WRONG_GROUND(b, not_on)) continue;
        if (!may_be_seen && (*(const uint32_t *)(const void *)((const char *)b + FLAGS) & IN_PICTURE)) continue;
        if (!any_door) { DOOR_OF(b, &x, &y, 1); if (!A_WAY_AT(x, y)) continue; }
        if (!wish) return b;
        if (!MISSES(WISHES, (char *)b + 4, wish, &x, 1, 0) && (least < 0 || x >= least)) return b;
    }
    return NULL;
}

#define PICK 0xc8e990u
void visits_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd034u, 0xe58d3010u };
    if (!m) return;
    if (memcmp((const void *)(m->base + PICK), known, sizeof known) || !(g_pick = (Pick)so_hook_keep(m->base + PICK, (void *)pick))) {
        LOGW("patch", "whoever has a job looks through the whole town for his way: the library is not the one it was written for");
        return;
    }
    g_base = m->base;
    LOGI("patch", "whoever has a job finds his way faster");
}
