// The marked squares while an area is selected or built on.
//
// When an area is selected the game marks its squares on maps of their own: eleven of them, one for each kind of ground, each as large as the town. For every picture it
// goes through all squares of all maps three times: how many marks of the one kind are there, how many of the other, and where are they? In a late town
// that is 24,000 squares a map and 688,000 steps for each picture, to find two marks: 3 to 4 pictures a second on a Vita.
//
// Here a map's marks are looked for once, by a loop that does nothing else, and kept until somebody sets or takes away a mark. A map without any isn't drawn.
#include "squares.h"
#include "roads.h"
#include "still.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include <stdlib.h>
#include <string.h>

typedef struct { int32_t number; uint16_t flags, a; } Square;
enum { SIDES = 15, ONE = 16, OTHER = 32, MARKS = ONE | OTHER, USED = MARKS | SIDES, A_BLOCK = 16, BLOCK_BYTES = 384 };                  // the two kinds of marks, and which sides have a neighbour; a block: 4 by 4 squares, then their corners
typedef struct { Square *square; int32_t x, y, in_block; } At;                                         // where the game's loops are: x and y of the block
typedef struct {
    uint32_t a[36];
    const int32_t *size, *first;                 // blocks across and down; the first one's place
    uint32_t b[4];
    Square **blocks;                             // NULL: nothing was ever there
} Map;
_Static_assert(offsetof(Map, size) == 144 && offsetof(Map, blocks) == 168, "the game's layout");

// ---- the marks of a map ----------------------------------------------------------------------------------------------------
// Which blocks have marks at all is known for each map. When a mark comes or goes only its own block is looked at, so a map of 1,500 blocks isn't gone through again for each step of
// the finger. (Up to 0.4.6 it was, eleven times in every picture while an area was drawn: a fifth of all the work then.)
enum { MAPS = 24, MOST = 4096, TRUST = 120, BLOCKS = 4096 };                 // more marks than MOST: the game's own way. TRUST: after so many frames they are looked for anew in any case
typedef struct { const Map *map; Square **blocks; uint32_t change, frame, used[BLOCKS / 32]; int n, room, all; bool listed; At *at; } Marks;
static Marks g_marks[MAPS];
static uint32_t g_change = 1, g_frame;           // counts whenever a mark comes or goes and nobody knows on which map
static const Map *g_on;                          // the map the game marks a line on just now
void squares_new_frame(void) { g_frame++; }
static bool is_used(const Square *s) {
    unsigned any = 0;
    for (int k = 0; k < A_BLOCK; k++) any |= s[k].flags;
    return any & USED;
}
// The map and the block of a square. The next one is mostly in the same block, or on the same map
static bool block_of(const Square *s, Marks **of, int *block) {
    static int last_map, last_block;
    for (int round = 0; round < 1 + MAPS; round++) {
        Marks *m = &g_marks[round ? round - 1 : last_map];
        if (!m->map || m->change != g_change || m->blocks != m->map->blocks || m->all > BLOCKS) continue;
        for (int i = round ? 0 : last_block, end = round ? m->all : last_block + 1; i < end && i < m->all; i++)
            if ((uintptr_t)s - (uintptr_t)m->blocks[i] < BLOCK_BYTES && m->blocks[i]) { *of = m; *block = i; last_map = (int)(m - g_marks); last_block = i; return true; }
        if (round) continue;
        for (int i = 0; i < m->all; i++) if ((uintptr_t)s - (uintptr_t)m->blocks[i] < BLOCK_BYTES && m->blocks[i]) { *of = m; *block = i; last_block = i; return true; }
    }
    return false;
}
static void changed(const Map *map) {
    still_not();
    if (!map) { g_change++; return; }
    for (int i = 0; i < MAPS; i++) if (g_marks[i].map == map) g_marks[i].map = NULL;
}

static void changed_at(const Square *s) {        // a mark of this square came or went
    Marks *m;
    int i;
    if (!block_of(s, &m, &i)) { changed(g_on); return; }
    still_not();
    const Square *b = m->blocks[i];
    if (is_used(b)) m->used[i / 32] |= 1u << i % 32; else m->used[i / 32] &= ~(1u << i % 32);
    m->listed = false;
}
static void find_used(Marks *m) {                // all blocks
    memset(m->used, 0, sizeof m->used);
    m->all = m->map->size[0] * m->map->size[1];
    for (int i = 0; i < m->all && i < BLOCKS; i++) {
        const Square *s = m->map->blocks[i];
        if (!s) continue;
        __builtin_prefetch(s + 8);
        if (is_used(s)) m->used[i / 32] |= 1u << i % 32;
    }
}
static bool look(Marks *m) {
    const int wide = m->map->size[0], all = m->all;
    m->n = 0;
    for (int i = 0; i < all; i++) {
        if (all <= BLOCKS && !m->used[i / 32]) { i |= 31; continue; }
        Square *s = m->map->blocks[i];
        if (!s || !(all <= BLOCKS ? m->used[i / 32] >> i % 32 & 1 : is_used(s))) continue;
        for (int k = 0; k < A_BLOCK; k++) {
            if (!(s[k].flags & USED)) continue;
            if (m->n == m->room) {
                const int room = m->room ? m->room * 2 : 64;
                At *more = m->n < MOST ? realloc(m->at, (size_t)room * sizeof *more) : NULL;
                if (!more) return false;
                m->at = more;
                m->room = room;
            }
            m->at[m->n++] = (At){ s + k, m->map->first[0] + i % wide, m->map->first[1] + i / wide, k };
        }
    }
    return true;
}
static const Marks *marks_of(const Map *map) {   // NULL: too many, or no memory
    static unsigned next;
    int i = 0;
    while (i < MAPS && g_marks[i].map != map) i++;
    if (i == MAPS) i = (int)(next++ % MAPS);
    Marks *m = &g_marks[i];
    const bool known = m->map == map && m->blocks == map->blocks && m->change == g_change && g_frame - m->frame < TRUST + (uint32_t)i;      // (not all in the same frame)
    if (known && m->listed) return m;
    m->map = map;
    m->listed = false;
    if (!map->size || !map->blocks) { m->map = NULL; return NULL; }
    if (!known) {
        find_used(m);
        m->blocks = map->blocks;
        m->change = g_change;
        m->frame = g_frame;
    }
    if (!look(m)) return NULL;
    m->listed = true;
    return m;
}

// ---- the game's loops, while they are after marks only -----------------------------------------------------------------------
static struct { const Marks *marks; const Map *map; int i; } g_loop;
static int (*g_count)(const Map *map, int kind);
static void (*g_first)(At *out, const Map *map);
static void (*g_next)(At *out, const Map *map, const At *after);
static void SFP (*g_draw)(void *tool, const Map *map, void *look, float inset);
static void (*g_join)(Map *map);

static int count(const Map *map, int kind) {
    if (g_loop.map != map || kind < 1 || kind > 2) return g_count(map, kind);
    int n = 0;
    for (int i = 0; i < g_loop.marks->n; i++) {
        const uint16_t f = g_loop.marks->at[i].square->flags;
        n += (f & ONE ? 1 : f & OTHER ? 2 : 0) == kind;
    }
    return n;
}
static At here(void) { return g_loop.i < g_loop.marks->n ? g_loop.marks->at[g_loop.i++] : (At){ NULL, -1, -1, -1 }; }
static void first(At *out, const Map *map) { if (g_loop.map == map) { g_loop.i = 0; *out = here(); } else g_first(out, map); }
static void next(At *out, const Map *map, const At *after) { if (g_loop.map == map) *out = here(); else g_next(out, map, after); }

static void only_marks(const Map *map, const Marks *m) {
    g_loop.marks = m;
    g_loop.map = m ? map : NULL;
    g_loop.i = 0;
}
static void SFP draw(void *tool, const Map *map, void *what, float inset) {
    const Marks *m = marks_of(map);
    if (m && !m->n) return;
    only_marks(map, m);
    g_draw(tool, map, what, inset);
    g_loop.map = NULL;
}
// The town's own maps, of its roads and pads: there these bits say what lies on a square, and the road tool sets them itself, without a word to anybody here. So nothing is taken
// for known. (Up to 0.5.4 test 2 it was, for up to 120 frames: pads that were laid quickly weren't to be seen until the tool was opened again.)
static void look_again(const Map *map) {
    if (roads_is_towns(map)) for (int i = 0; i < MAPS; i++) if (g_marks[i].map == map) g_marks[i].map = NULL;
}
static void join(Map *map) {                     // finds out which marks have a neighbour, so that there is no line between them
    look_again(map);
    const Marks *m = marks_of(map);
    if (m && !m->n) return;
    only_marks(map, m);
    g_join(map);
    g_loop.map = NULL;
}
// What a map's ground looks like: a layer of tiles (tiles.c). While selecting it is made anew for the maps with marks in every frame, and for the town's own maps, with thousands
// of roads, whenever anything was picked up or put down, though it hardly ever changes. false: the map is what it was when this layer was made last
typedef struct { uint32_t functions; const Map *map; const uintptr_t *shape; uintptr_t a[3], picture; } Ground;
// `functions` counts as well: the game makes a new layer twice, first as a road and then as what it is, a river for example, whose edges are round. (Up to 0.5.2 the second time was
// taken for the same: after each start a path of plain dirt had the plank edge of the dirt road, until something was laid.)
typedef struct { const Ground *of; uintptr_t was[6]; uint32_t sum; } Made;
static Made g_made[MAPS];
static bool g_here;                              // everything is in place
static uint32_t sum_of(const Map *map) {
    uint32_t sum = 2166136261u;
    const int all = map->size[0] * map->size[1];
    for (int i = 0; i < all; i++) {
        const uint32_t *w = (const uint32_t *)(const void *)map->blocks[i];
        if (!w) continue;
        sum = (sum ^ (uint32_t)i) * 16777619u;
        for (int k = 0; k < BLOCK_BYTES / 4; k += 8) {
            __builtin_prefetch(w + k + 32);
            sum = (sum ^ w[k] ^ w[k + 1] << 7 ^ w[k + 2] << 13 ^ w[k + 3] << 19) * 16777619u;
            sum = (sum ^ w[k + 4] ^ w[k + 5] << 7 ^ w[k + 6] << 13 ^ w[k + 7] << 19) * 16777619u;
        }
    }
    return sum;
}
static void as_it_is(Made *m, const Ground *g) {
    const uintptr_t now[6] = { g->functions, (uintptr_t)g->shape, g->shape ? g->shape[1] : 0, g->shape ? g->shape[2] : 0, g->picture, (uintptr_t)g->map->blocks };
    m->of = g;
    memcpy(m->was, now, sizeof now);
}
static Made g_making;
bool squares_begin(const void *layer) {
    const Ground *g = layer;
    if (!g_here) return true;
    look_again(g->map);
    const Marks *m = marks_of(g->map);
    as_it_is(&g_making, g);
    g_making.sum = m && !m->n ? 0 : sum_of(g->map);
    for (int i = 0; i < MAPS; i++) if (g_made[i].of == g && !memcmp(&g_made[i], &g_making, sizeof g_making)) return false;
    only_marks(g->map, m);
    return true;
}
void squares_end(const void *layer) {
    static unsigned next;
    g_loop.map = NULL;
    if (!g_here) return;
    int i = 0;
    while (i < MAPS && g_made[i].of != layer) i++;
    if (i == MAPS) i = (int)(next++ % MAPS);
    as_it_is(&g_made[i], layer);
    g_made[i].sum = g_making.sum;
    still_not();                                 // (the picture that is kept has the ground as it was)
}

// ---- who changes marks: these do what the game's do, and count -----------------------------------------------------------------
static void set(Square *s, int kind, int on) {
    const uint16_t bit = kind == 1 ? ONE : kind == 2 ? OTHER : 0, was = s->flags;
    s->flags = on ? was | bit : was & (uint16_t)~bit;
    if (s->flags != was) changed_at(s);
}
static void make(Square *s, int kind) {
    const uint16_t was = s->flags;
    s->flags = (was & (uint16_t)~MARKS) | (kind == 1 ? ONE : kind == 2 ? OTHER : 0);
    if (s->flags != was) changed_at(s);
}
static void take(Square *s) {
    const uint16_t was = s->flags;
    s->flags &= (uint16_t)~MARKS;
    if (was & MARKS) changed_at(s);
}
static void take_all(Square *s) {                // and its sides
    const uint16_t was = s->flags;
    s->flags &= (uint16_t)~(MARKS | 15);
    if (was & USED) changed_at(s);
}
static void sides(Square *s, uint16_t now) {     // (of a marked one it is known already)
    const uint16_t was = s->flags;
    s->flags = now;
    if (!(was & MARKS) && !(was & SIDES) != !(now & SIDES)) changed_at(s);
}
static void set_sides(Square *s, int all) { sides(s, (uint16_t)((s->flags & ~SIDES) | all)); }
static void set_side(Square *s, int which, int on) { sides(s, (uint16_t)(on ? s->flags | which : s->flags & ~which)); }
static void clear(Map *map) {                    // only blocks with marks are in use on these maps. The game wiped all of them, half a megabyte each
    const Marks *m = marks_of(map);
    if (m) for (int i = 0; i < m->n; i++) memset(m->at[i].square - m->at[i].in_block, 0, BLOCK_BYTES);
    else for (int i = map->size[0] * map->size[1] - 1; i >= 0; i--) if (map->blocks[i]) memset(map->blocks[i], 0, BLOCK_BYTES);
    if (!m || m->n) changed(map);
}
static int (*g_mark)(Map *map, int x, int y, int x1, int y1, int kind, int apart);
static int mark(Map *map, int x, int y, int x1, int y1, int kind, int apart) {
    g_on = map;
    const int done = g_mark(map, x, y, x1, y1, kind, apart);
    g_on = NULL;
    return done;
}

static const struct { uint32_t at, code[2]; void *fn, *original; } g_places[] = {
    { 0x10598ecu, { 0xe92d4ff0u, 0xe28db01cu }, (void *)count, &g_count },
    { 0x1056b84u, { 0xe92d4c70u, 0xe28db010u }, (void *)first, &g_first },
    { 0x1056c2cu, { 0xe92d4ff0u, 0xe28db01cu }, (void *)next, &g_next },
    { 0x1156650u, { 0xe92d4ff0u, 0xe28db01cu }, (void *)draw, &g_draw },
    { 0x105915cu, { 0xe92d4ff0u, 0xe28db01cu }, (void *)join, &g_join },
    { 0x1055618u, { 0xe92d4ff0u, 0xe28db01cu }, (void *)mark, &g_mark },
    { 0xff490cu, { 0xe1d020b4u, 0xe3c2200fu }, (void *)set_sides, NULL },
    { 0xff4944u, { 0xe1d0c0b4u, 0xe3520000u }, (void *)set_side, NULL },
    { 0xff4870u, { 0xe3510002u, 0 }, (void *)set, NULL },
    { 0xff48b0u, { 0xe1d020b4u, 0xe3510001u }, (void *)make, NULL },
    { 0xff48ecu, { 0xe1d010b4u, 0xe3c11030u }, (void *)take, NULL },
    { 0xff48fcu, { 0xe1d010b4u, 0xe3c1103fu }, (void *)take_all, NULL },
    { 0x1054b3cu, { 0xe92d4c70u, 0xe28db010u }, (void *)clear, NULL },
};
void squares_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        for (int k = 0; k < 2; k++)
            if (g_places[i].code[k] && ((const uint32_t *)(m->base + g_places[i].at))[k] != g_places[i].code[k]) {
                LOGW("patch", "marked squares are looked for all over the town: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
                return;
            }
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) {
        if (!g_places[i].original) { so_hook_arm(m->base + g_places[i].at, g_places[i].fn); continue; }
        void *original = so_hook_keep(m->base + g_places[i].at, g_places[i].fn);
        if (!original) { LOGW("patch", "marked squares: no way to keep %#x", (unsigned)g_places[i].at); return; }
        memcpy(g_places[i].original, &original, sizeof original);
    }
    g_here = true;
    LOGI("patch", "marked squares are found at once");
}
