// The town's ten maps of roads, rivers and paths, made faster. They come out exactly as the game's own.
//
// For each kind (road, river, pavement, ...) the game keeps a map of the whole town: blocks of 4x4 pieces, each piece again 4x4
// corners. It says which pieces are neighbours, so that corners and crossings can be drawn and people know where to walk.
// When one building comes or goes, or is moved, it makes all ten anew (0x105aca0): 0.7 s on the bench in a town with 2000 pieces of
// road. That was the slowness in edit mode, and part of the pauses after a quest. Three things made it so slow:
//
// 1. For every corner of every piece it asks which picture belongs there, only to find out which kinds of picture the map needs at all.
//    To answer that it looks at the 8 neighbours, each time from the start: some 20,000 instructions a piece. A piece
//    has the same neighbours for all of its 16 corners. mark_kinds() looks at them once.
// 2. Then it goes through the buildings, ten times, to find those that stand on a piece. Nearly none does. put_building() finds
//    that out quickly and asks the game's own function only for the few that do.
// 3. At the end of the loading, the buildings of Krustyland (the town's second land) are taken out one by one (0x100a140), and after each
//    all ten maps are made anew. A town with 950 of those never got through that. Now they are made once, at the end.
// 4. And still that was 2.4 s on a Vita in the biggest town, each time something is turned round, put down or bought. But then only a few blocks can
//    have changed. So it is remembered where every building stood and what every block was like, and only those that are different are made
//    anew, with all that stands on them: update(). (With CHECK_ORDER=1 the bench makes everything anew after that and compares.)
#include "roads.h"
#include "groups.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

// ---- the game's map ------------------------------------------------------------------------------------------------------
typedef struct { int32_t id; uint16_t flags, unused; } Piece;
enum { JOINED = 15, ROAD = 16, EDGE = 32, SOLID = ROAD | EDGE, PASSING = 0x3c0, BY_BUILDINGS = 0x7c0 };    // flags. JOINED: to which of its four neighbours
typedef struct { Piece piece[4][4]; uint8_t corner[16][16]; } Block;
typedef struct { int32_t kind, left, right, top, end; } Area;                  // in corners; the first that has a place counts
typedef struct Areas { int32_t otherwise; const Area *first, *last; } Areas;
typedef struct Map {
    const uintptr_t *functions;
    uint32_t a[4];
    int32_t across, down, left, top;             // blocks, and the place of the first
    uint32_t b;
    int32_t edge_style;
    uint32_t c[4];
    int32_t road_kind;
    uint32_t d[10];
    int32_t road_style;
    uint32_t e[9];
    const int32_t *size, *start;                 // the same four numbers again
    uint32_t f[3];
    const struct Areas *areas;                   // what is there without a road
    Block **block;
    const struct Map *over;                      // another map whose pieces count as well
    uint32_t kinds;                              // a bit for each kind of picture that is needed
    int32_t roads;                               // how many pieces of road
} Map;
_Static_assert(offsetof(Block, corner) == 128 && offsetof(Map, across) == 20 && offsetof(Map, edge_style) == 40 && offsetof(Map, road_kind) == 60 &&
               offsetof(Map, road_style) == 104 && offsetof(Map, size) == 144 && offsetof(Map, areas) == 164 && offsetof(Map, over) == 172 &&
               offsetof(Map, roads) == 180, "the game's layout");
enum { DO_COPY = 3, DO_KIND = 5, DO_HAS = 6 };   // places in its table of functions

static uintptr_t g_base;
static void (*g_make_maps)(int), (*g_mark_kinds)(Map *, int), (*g_put_building)(Map *, void *);
static int (*g_move_list)(void *, const uint32_t *const *);
#define PICTURES(map, what) ((const int32_t *(*)(const void *, int))(g_base + 0xd19630u))((const char *)(map) + 8, what)     // or NULL
#define CORNER_IS_WHOLE(piece, x, y) ((int (*)(Piece, int, int))(g_base + 0x105b464u))(piece, x, y)

static int area_at(const Areas *a, int x, int y) {                           // (0xfc4d44)
    for (const Area *r = a->first; r != a->last; r++) if (r->left <= x && x < r->right && r->top <= y && y < r->end) return r->kind;
    return a->otherwise;
}
// Is it the same everywhere in these n x n corners?
static bool one_area(const Areas *a, int x, int y, int n, int *kind) {
    for (const Area *r = a->first; r != a->last; r++) {
        if (r->left >= x + n || r->right <= x || r->top >= y + n || r->end <= y) continue;
        *kind = r->kind;
        return r->left <= x && r->right >= x + n && r->top <= y && r->end >= y + n;
    }
    *kind = a->otherwise;
    return true;
}

static const Block *block_at(const Map *m, int x, int y) {                   // NULL: none there
    x -= m->left;
    y -= m->top;
    return x < 0 || y < 0 || x >= m->across || y >= m->down ? NULL : m->block[y * m->size[0] + x];
}
static const Piece *piece_at(const Map *m, int x, int y) {                   // counted in pieces
    const Block *b = block_at(m, x >> 2, y >> 2);
    return b ? &b->piece[y & 3][x & 3] : NULL;
}
static unsigned flags_in(const Block *b) {                                   // of all its pieces together
    unsigned f = 0;
    for (int k = 0; k < 16; k++) f |= b->piece[k / 4][k % 4].flags;
    return f;
}
static unsigned flags_at(const Map *m, int x, int y) {
    const Piece *p = piece_at(m, x, y), *o;
    if (!p) return 0;
    unsigned f = p->flags;
    if (m->over && (o = piece_at(m->over, x, y))) f |= o->flags & (ROAD | JOINED);
    return f;
}

// Which kinds of picture one piece needs: 0x105d5f0, asked for each of its corners
enum { NO_PICTURES = 0, NO_EDGE = 5, SEA = 11 };
typedef struct { const int32_t *road, *edge; } Pictures;                     // [1]: with neighbours all around, [2]: without
static uint32_t bit(int kind) { return (kind & 0xff) < 32 ? 1u << kind : 0; }

static uint32_t kinds_of(const Map *m, const Pictures *p, int px, int py) {
    const unsigned f = flags_at(m, px, py);
    const bool road = f & ROAD, known_style = m->road_style >= 0 && m->road_style <= 2;
    if (road && !p->road) return bit(NO_PICTURES);
    const bool is_road = road && known_style, is_edge = !is_road && (f & EDGE);
    const int32_t *t = is_road ? p->road : p->edge;
    if (is_edge && (!t || m->edge_style != 2)) return bit(NO_EDGE);
    const bool by_neighbours = is_edge || (is_road && (m->road_style == 2 || (m->road_style == 0 && m->road_kind == 1)));
    unsigned near = 0;                           // the 3x3 pieces around it, a bit for each, from the top left
    if (by_neighbours) for (int k = 0; k < 9; k++) if (flags_at(m, px + k % 3 - 1, py + k / 3 - 1) & SOLID) near |= 1u << k;
    uint32_t kinds = 0;
    for (int y = 0; y < 4; y++) {
        for (int x = 0; x < 4; x++) {
            if (!is_edge && !(is_road && m->road_style == 2)) {              // (nobody asks what is there otherwise)
                int area = area_at(m->areas, px * 4 + x, py * 4 + y);
                if (!is_road || area == SEA) { kinds |= bit(area); continue; }
            }
            bool whole;
            if (by_neighbours) {                 // the corners around this one are in up to three other pieces
                unsigned need = 0;
                for (int j = y == 0 ? 0 : 1; j <= (y == 3 ? 2 : 1); j++) for (int i = x == 0 ? 0 : 1; i <= (x == 3 ? 2 : 1); i++) need |= 1u << (j * 3 + i);
                whole = (near & need) == need;
            } else whole = m->road_style == 1 || CORNER_IS_WHOLE(((Piece){ 0, (uint16_t)f, 0 }), x, y);
            kinds |= bit(t[whole ? 1 : 2]);
        }
    }
    return kinds;
}

static bool known(const Map *m) {                // is it the kind of map this was written for?
    return m->functions[DO_COPY] == g_base + 0x10551a0u && m->functions[DO_KIND] == g_base + 0x105d5f0u && m->functions[DO_HAS] == g_base + 0x10567f8u &&
           m->size[0] == m->across && m->size[1] == m->down && m->start[0] == m->left && m->start[1] == m->top;
}
// One block without its buildings. Which kinds of picture does it need, and how many pieces of road are there?
static uint32_t kinds_in(const Map *m, const Pictures *p, int bx, int by) {
    const Block *b = m->block[by * m->across + bx], *o;
    const int left = (bx + m->left) * 4, top = (by + m->top) * 4;
    int kind;
    bool bare = one_area(m->areas, left * 4, top * 4, 16, &kind);            // most of them: land without any piece
    if (bare) bare = !(flags_in(b) & SOLID) && !(m->over && (o = block_at(m->over, left >> 2, top >> 2)) && (flags_in(o) & ROAD));
    if (bare) return bit(kind);
    uint32_t kinds = 0;
    for (int k = 0; k < 16; k++) kinds |= kinds_of(m, p, left + k % 4, top + k / 4);
    return kinds;
}
static void clear_block(Block *b) {
    memset(b->corner, 0, sizeof b->corner);
    for (int k = 0; k < 16; k++) {
        Piece *piece = &b->piece[k / 4][k % 4];
        piece->flags &= (uint16_t)~PASSING;
        piece->id = -1;
    }
}
static int roads_in(const Block *b) {
    int n = 0;
    for (int k = 0; k < 16; k++) n += (b->piece[k / 4][k % 4].flags & ROAD) != 0;
    return n;
}

// ---- how it all was the last time ---------------------------------------------------------------------------------------------
// COPY: the place of the eleventh map, the copy on which a road is laid before it is accepted. It is the same one from step to step, so it
// is remembered like the ten.
enum { MAPS = 10, COPY = MAPS, MOST_CHANGED = 48 };
typedef struct { uint32_t flags, kinds, ids; } Was;                           // flags: of its pieces, as one number; ids: whose building is on each, the same way
typedef struct { const void *b, *skin, *kind; int32_t turned; int16_t row, column, rows, columns; } Stood;                        // in corners
static struct { const Map *m; Was *block; int blocks, left, top; Block **at; uint32_t areas; bool good; } g_was[MAPS + 1];
static struct { Stood *now, *before; int n, room; bool good; } g_stood;
static struct { Stood at[MOST_CHANGED * 2]; int n; } g_changed;               // the places that changed
static bool g_round_is_whole;                    // a whole round of the game's is going on: all is written down

static uint32_t sum_of(const void *data, size_t n) {
    uint32_t sum = 2166136261u;
    for (const uint32_t *w = data; n >= 4; n -= 4) sum = (sum ^ *w++) * 16777619u;
    return sum;
}
static uint32_t flags_of(const Block *b) {
    uint32_t sum = 2166136261u;
    for (int k = 0; k < 16; k++) sum = (sum ^ (b->piece[k / 4][k % 4].flags & (uint16_t)~BY_BUILDINGS)) * 16777619u;
    return sum;
}
static uint32_t ids_of(const Block *b) {
    uint32_t sum = 2166136261u;
    for (int k = 0; k < 16; k++) sum = (sum ^ (uint32_t)b->piece[k / 4][k % 4].id) * 16777619u;
    return sum;
}
static uint32_t areas_of(const Map *m) { return sum_of(m->areas->first, (size_t)((const char *)m->areas->last - (const char *)m->areas->first)) ^ (uint32_t)m->areas->otherwise; }
static Map *map_number(int i) { return ((Map *(*)(int))(g_base + 0xf0af80u))(i); }
static int number_of(const Map *m) {
    for (int i = 0; i < MAPS; i++) if (map_number(i) == m) return i;
    return -1;
}
static Was *room_for(int i, const Map *m) {       // to write down what its blocks are like
    const int n = m->across * m->down;
    if (g_was[i].blocks < n) {
        heap_give(g_was[i].block);
        g_was[i].block = heap_take((size_t)n * sizeof(Was));
        g_was[i].blocks = g_was[i].block ? n : 0;
    }
    return g_was[i].block;
}

static bool update_one(Map *m);
static void remember_copy(Map *m);
static unsigned g_round;                         // goes up with each time that all buildings are looked at. 0: nobody does
static unsigned next_round(void) {
    static unsigned rounds;
    if (!++rounds) rounds = 1;
    return rounds;
}
static void mark_kinds(Map *m, int buildings) {
    if (!known(m)) { const int i = number_of(m); if (i >= 0) g_was[i].good = false; g_mark_kinds(m, buildings); return; }
    if (buildings) {                              // this one, with all that stands on it. (The game does that when a piece of road is put down.)
        if (update_one(m)) return;
        const int i = number_of(m);
        if (i >= 0) g_was[i].good = false;
        // (Mostly the eleventh map then: the copy with the road that somebody is just laying. A round of its own, or each building would count as one that was put down now)
        const uint64_t from = work_begin();
        const unsigned round = g_round;
        if (!round) g_round = next_round();
        g_mark_kinds(m, buildings);
        g_round = round;
        if (i < 0 && !round) remember_copy(m);
        work_end(WORK_MAPS, from, 0);
        return;
    }
    const Pictures p = { PICTURES(m, 1), PICTURES(m, 2) };
    const int number = g_round_is_whole ? number_of(m) : -1;
    Was *was = number >= 0 ? room_for(number, m) : NULL;
    m->kinds = 0;
    m->roads = 0;
    for (int by = 0; by < m->down; by++) {
        for (int bx = 0; bx < m->across; bx++) {
            const int k = by * m->across + bx;
            Block *b = m->block[k];
            if (!b) continue;
            const uint32_t kinds = kinds_in(m, &p, bx, by);
            clear_block(b);
            m->kinds |= kinds;
            m->roads += roads_in(b);
            if (was) was[k] = (Was){ flags_of(b), kinds, 0 };
        }
    }
    if (number < 0) return;
    g_was[number].good = was != NULL;
    g_was[number].m = m;
    g_was[number].left = m->left;
    g_was[number].top = m->top;
    g_was[number].at = m->block;
    g_was[number].areas = areas_of(m);
}

// ---- the buildings on it ------------------------------------------------------------------------------------------------------
// What the game's own function looks at (0x106f5f0): the corners from a building's place on. It only does something where
// there is a piece. A building is asked for once for each of the ten maps: how big it is, is kept for the next.
typedef struct { const uintptr_t *functions; } Building;
enum { DO_PLACE = 28 };

static void note_place(const Building *b);
static void put_building(Map *m, void *building) {
    static struct { const Building *b; unsigned round; int row, column; float wide, deep; } last;
    const Building *b = building;
    if (!g_round) note_place(b);                 // (one by itself, between the rounds)
    if (!known(m) || !g_round) { g_put_building(m, building); return; }
    if (last.b != b || last.round != g_round) {
        float at[8];
        ((void (*)(float *, const Building *))b->functions[DO_PLACE])(at, b);
        ((void (*)(const float *, int *, int *))(g_base + 0xf809a8u))(at, &last.row, &last.column);          // (counted in corners)
        last.wide = ((SFP float (*)(const Building *))(g_base + 0x10b5160u))(b);
        last.deep = ((SFP float (*)(const Building *))(g_base + 0x10bd5b8u))(b);
        last.column = (int)((float)last.column - last.wide);
        last.b = b;
        last.round = g_round;
    }
    for (int y = last.row; (float)last.row + last.deep > (float)y; y = (y | 3) + 1)
        for (int x = last.column; (float)last.column + last.wide > (float)x; x = (x | 3) + 1)
            if (piece_at(m, y >> 2, x >> 2)) { g_put_building(m, building); return; }
}

// ---- only what changed --------------------------------------------------------------------------------------------------------
typedef struct { uint32_t a[183]; struct { const uintptr_t *functions; void ***blocks; uint32_t room; Places list; } *all; } Land;
_Static_assert(offsetof(Land, all) == 732 || sizeof(void *) != 4, "the game's layout");
#define FIELD(b, at, type) (*(const type *)(const void *)((const char *)(b) + (at)))
enum { NODE = 40, SKIN = 292, KIND = 300, TURNED = 384, KIND_FLAGS = 240, NOT_ON_MAPS = 8 };

static Stood where_it_stands(const Building *b) {
    float at[8];
    int row, column;
    ((void (*)(float *, const Building *))b->functions[DO_PLACE])(at, b);
    ((void (*)(const float *, int *, int *))(g_base + 0xf809a8u))(at, &row, &column);
    const float wide = ((SFP float (*)(const Building *))(g_base + 0x10b5160u))(b), deep = ((SFP float (*)(const Building *))(g_base + 0x10bd5b8u))(b);
    return (Stood){ b, FIELD(b, SKIN, void *), FIELD(b, KIND, void *), FIELD(b, TURNED, int32_t), (int16_t)row, (int16_t)(int)((float)column - wide), (int16_t)ceilf(deep), (int16_t)ceilf(wide) };
}
static bool is_same(const Stood *a, const Stood *b) { return !memcmp(a, b, sizeof *a); }
static bool changed(Stood s) {
    if (g_changed.n == MOST_CHANGED * 2) return false;
    g_changed.at[g_changed.n++] = s;
    return true;
}
static Stood g_noted[16];                        // put on the maps by itself since the last round: those places are made anew then
static int g_notes;
static void note_place(const Building *b) {
    const Stood s = where_it_stands(b);
    if (g_notes && is_same(&g_noted[g_notes - 1], &s)) return;               // (once for each map)
    if (g_notes == 16) { g_stood.good = false; return; }
    g_noted[g_notes++] = s;
}
enum { ROWS = 32768 };
static uint16_t g_row[ROWS];                     // 1 + the number of a building that stood somewhere, by its address
static unsigned row_of(const void *b) { return ((uint32_t)(uintptr_t)b >> 3) * 2654435761u >> 17; }
static bool number_by_address(const Stood *s, int n) {
    memset(g_row, 0, sizeof g_row);
    for (int i = 0; i < n && i < ROWS / 2; i++) {
        unsigned r = row_of(s[i].b);             // (one that was found already has none: nobody asks for it again)
        if (!s[i].b) continue;
        while (g_row[r]) r = (r + 1) % ROWS;
        g_row[r] = (uint16_t)(i + 1);
    }
    return true;
}
static int find_by_address(const Stood *s, const void *b) {
    for (unsigned r = row_of(b); g_row[r]; r = (r + 1) % ROWS) if (s[g_row[r] - 1].b == b) return g_row[r] - 1;
    return -1;
}
// Each building is in five places of the memory. A Vita waits for one after the other, unless it is told which come next: a fifth of a second
static void fetch_soon(void *const *at, void *const *last, int left) {
    if (left > 7 && at + 6 < last && at[6]) { const char *b = at[6]; __builtin_prefetch(b); __builtin_prefetch(b + NODE); __builtin_prefetch(b + KIND); __builtin_prefetch(b + TURNED); }
    if (left < 4 || at + 3 >= last || !at[3]) return;
    const char *node = FIELD(at[3], NODE, char *);
    if (node) { __builtin_prefetch(node + 16); __builtin_prefetch(node + 48); }
}
// Where does everything stand, and what is different from the last time? false: too much, or it isn't known how it was
static bool look_at_buildings(void) {
    const Land *l = ((const Land *(*)(void))(g_base + 0xf096fcu))();
    const Places *p = &l->all->list;
    const int most = places_count(p), had = g_stood.n;
    bool good = g_stood.good;
    if (most > g_stood.room) {
        const int room = most + most / 8 + 64;
        Stood *now = heap_take((size_t)room * sizeof *now), *before = heap_take((size_t)room * sizeof *before);
        if (!now || !before) { heap_give(now); heap_give(before); g_stood.good = false; return false; }
        if (g_stood.now) memcpy(now, g_stood.now, (size_t)had * sizeof *now);
        heap_give(g_stood.now);
        heap_give(g_stood.before);
        g_stood.now = now;
        g_stood.before = before;
        g_stood.room = room;
    }
    Stood *old = g_stood.now, *now = g_stood.before;
    void **at = p->begin.at, **last = p->begin.last, ***block = p->begin.block;
    int n = 0, k = 0;
    bool by_address = false;
    for (int i = 0; i < g_notes; i++) good = good && changed(g_noted[i]);
    g_notes = 0;
    for (int i = 0; i < most; i++) {
        const Building *b = *at;
        if (++at == last) { at = *++block; last = at + BLOCK; }
        fetch_soon(at, last, most - i - 1);
        if (!b || (FIELD(FIELD(b, KIND, char *), KIND_FLAGS, uint8_t) & NOT_ON_MAPS)) continue;
        now[n] = where_it_stands(b);
        if (good) {                               // the list is in the order of drawing: most are where they were, or a place further on
            int j = k;
            while (j < had && j < k + 4 && old[j].b != b) j++;
            if (j >= had || old[j].b != b) {
                if (!by_address) by_address = number_by_address(old, had);
                j = find_by_address(old, b);
            }
            if (j >= 0) k = j + 1;
            if (j >= 0 && is_same(&old[j], &now[n])) old[j].b = NULL;
            else good = changed(now[n]);
        }
        n++;
    }
    for (int j = 0; good && j < had; j++) if (old[j].b) good = changed(old[j]);
    g_stood.now = now;
    g_stood.before = old;
    g_stood.n = n;
    g_stood.good = true;
    if (!good || g_changed.n) g_was[COPY].good = false;       // (the copy may still have what was there before)
    return good;
}

enum { AHEAD = 4, CHANGED = 2 };
static uint8_t g_anew[64 * 128];                 // the blocks of one map that are made anew
static bool over_changed(const Map *m, const Stood *s) {
    for (int x = s->row >> 4; x <= (s->row + s->rows - 1) >> 4; x++)
        for (int y = s->column >> 4; y <= (s->column + s->columns - 1) >> 4; y++) {
            const int bx = x - m->left, by = y - m->top;
            if (bx >= 0 && by >= 0 && bx < m->across && by < m->down && g_anew[by * m->across + bx]) return true;
        }
    return false;
}
static void put_again(Map *m, const Stood *s) {  // only into the blocks that are made anew: in the others it stands already
    struct { Block *at, was; } kept[16];
    int n = 0;
    for (int x = s->row >> 4; x <= (s->row + s->rows - 1) >> 4; x++)
        for (int y = s->column >> 4; y <= (s->column + s->columns - 1) >> 4; y++) {
            const int bx = x - m->left, by = y - m->top;
            if (bx < 0 || by < 0 || bx >= m->across || by >= m->down || g_anew[by * m->across + bx] || !m->block[by * m->across + bx]) continue;
            kept[n].at = m->block[by * m->across + bx];
            kept[n].was = *kept[n].at;
            n++;
        }
    g_put_building(m, (void *)(uintptr_t)s->b);
    while (n-- > 0) *kept[n].at = kept[n].was;
}
static bool can_update(int i, const Map *m) {
    return known(m) && !m->over && m->across * m->down <= (int)sizeof g_anew && g_was[i].good && g_was[i].m == m && g_was[i].left == m->left && g_was[i].top == m->top &&
           g_was[i].at == m->block && g_was[i].blocks >= m->across * m->down && g_was[i].areas == areas_of(m);
}
static void update_map(int i, Map *m) {
    Was *was = g_was[i].block;
    const int all = m->across * m->down;
    int first = all, last = -1;
    memset(g_anew, 0, (size_t)all);
    // Blocks whose pieces are others now. They, and those around them, may need other pictures
    uint8_t *other = g_anew;
    int others = 0;
    for (int k = 0; k < all; k++) {
        const Block *b = m->block[k], *soon = m->block[k + AHEAD < all ? k + AHEAD : k];
        if (soon) for (int i = 0; i < 4; i++) __builtin_prefetch(soon->piece[i]);                // (each lies somewhere else: a tenth of a second on a Vita without that)
        if (!b) continue;
        const uint32_t f = flags_of(b);
        if (f == was[k].flags) continue;
        was[k].flags = f;
        other[k] = CHANGED;
        others++;
        if (k < first) first = k;
        last = k;
    }
    if (others) {
        const Pictures p = { PICTURES(m, 1), PICTURES(m, 2) };
        uint32_t kinds = 0;
        int roads = 0;
        for (int k = 0; k < all; k++) {
            if (!m->block[k]) continue;
            const int bx = k % m->across, by = k / m->across;
            bool near = false;
            if (k >= first - m->across - 1 && k <= last + m->across + 1)
                for (int y = by - 1; y <= by + 1 && !near; y++) for (int x = bx - 1; x <= bx + 1 && !near; x++) near = x >= 0 && y >= 0 && x < m->across && y < m->down && other[y * m->across + x] == CHANGED;
            if (near) was[k].kinds = kinds_in(m, &p, bx, by);
            kinds |= was[k].kinds;
            roads += roads_in(m->block[k]);
        }
        m->kinds = kinds;
        m->roads = roads;
    }
    for (int c = 0; c < g_changed.n; c++) {
        const Stood *s = &g_changed.at[c];
        for (int x = s->row >> 4; x <= (s->row + s->rows - 1) >> 4; x++)
            for (int y = s->column >> 4; y <= (s->column + s->columns - 1) >> 4; y++) {
                const int bx = x - m->left, by = y - m->top;
                if (bx >= 0 && by >= 0 && bx < m->across && by < m->down) g_anew[by * m->across + bx] = 1;
            }
    }
    // The game puts a map back as it was when somebody gives up laying a road, without what the buildings do to it
    for (int k = 0; k < all; k++) if (m->block[k] && !g_anew[k]) g_anew[k] = ids_of(m->block[k]) != was[k].ids;
    bool any = false;
    for (int k = 0; k < all; k++) if (g_anew[k] && m->block[k]) { clear_block(m->block[k]); any = true; }
    for (int k = 0; any && k < g_stood.n; k++) if (over_changed(m, &g_stood.now[k])) put_again(m, &g_stood.now[k]);
    for (int k = 0; k < all; k++) if (g_anew[k] && m->block[k]) was[k].ids = ids_of(m->block[k]);
}
// What the road that is being laid costs. The tool asks in every frame, and the game copies a whole map to find out: half of the tool's time,
// with nothing changed. The answer is kept until a piece of the map is other, or one of the ten maps was made again.
static unsigned g_maps_made;                     // goes up whenever a map is made: the real ones are part of the price as well
static int (*g_price)(const Map *, const void *);
static int road_price(const Map *m, const void *style) {
    static struct { const Map *m; const void *style; unsigned made; uint32_t pieces; int price; bool good; } last;
    if (!known(m)) return g_price(m, style);
    uint32_t pieces = 2166136261u;
    const int all = m->across * m->down;
    for (int k = 0; k < all; k++) {
        const Block *b = m->block[k], *soon = m->block[k + AHEAD < all ? k + AHEAD : k];
        if (soon) for (int i = 0; i < 4; i++) __builtin_prefetch(soon->piece[i]);
        if (b) pieces = (pieces ^ flags_of(b)) * 16777619u;
    }
    if (!last.good || last.m != m || last.style != style || last.made != g_maps_made || last.pieces != pieces) {
        last.price = g_price(m, style);
        last.m = m; last.style = style; last.made = g_maps_made; last.pieces = pieces; last.good = true;
    }
    return last.price;
}
static void **object(uint32_t code, uint32_t number) { return (void **)(g_base + code + 8 + *(const uint32_t *)(g_base + number)); }           // as the game's code finds it
static bool g_after_known;
static void after(bool all) {                    // what the game does when they are ready
    void *paths = *object(0x105af24u, 0x105af94u), *events = *object(0x105af38u, 0x105af9cu);
    if (paths) ((void (*)(void *))(g_base + 0xf0a64cu))(paths);
    if (all && events) ((void (*)(void *, int, int))(g_base + 0xea9b58u))(events, 193, 0);
}
// What the copy is like, after the game made it whole
static void remember_copy(Map *m) {
    g_was[COPY].good = false;
    if (!known(m) || m->over) return;
    Was *was = room_for(COPY, m);
    if (!was) return;
    const Pictures p = { PICTURES(m, 1), PICTURES(m, 2) };
    for (int by = 0; by < m->down; by++)
        for (int bx = 0; bx < m->across; bx++) {
            const int k = by * m->across + bx;
            const Block *b = m->block[k];
            if (b) was[k] = (Was){ flags_of(b), kinds_in(m, &p, bx, by), ids_of(b) };
        }
    g_was[COPY].good = true;
    g_was[COPY].m = m;
    g_was[COPY].left = m->left;
    g_was[COPY].top = m->top;
    g_was[COPY].at = m->block;
    g_was[COPY].areas = areas_of(m);
}
static bool update_one(Map *m) {
    int i = number_of(m);
    if (i < 0) i = COPY;
    if (!g_after_known || !can_update(i, m)) return false;
    g_changed.n = 0;
    // (what stands elsewhere now is still to be done for the other maps: so it is only noticed here, and all are made anew at the next round)
    if (!look_at_buildings() || g_changed.n) { g_stood.good = false; return false; }
    update_map(i, m);
    after(false);
    return true;
}
static bool update_all(void) {
    if (!g_after_known) return false;
    for (int i = 0; i < MAPS; i++) { const Map *m = map_number(i); if (m && !can_update(i, m)) return false; }
    g_changed.n = 0;
    if (!look_at_buildings()) return false;
    for (int i = 0; i < MAPS; i++) { Map *m = map_number(i); if (m) update_map(i, m); }
    after(true);
    return true;
}

// ---- all ten ------------------------------------------------------------------------------------------------------------------
static bool g_waits;                             // move_list() is at work
static int g_waiting;

static void make_all(int all) {
    g_round = next_round();
    g_round_is_whole = all != 0;
    if (!all) for (int i = 0; i < MAPS; i++) g_was[i].good = false;
    g_make_maps(all);
    g_round_is_whole = false;
    for (int i = 0; all && i < MAPS; i++) {
        const Map *m = g_was[i].good ? g_was[i].m : NULL;
        for (int k = 0; m && k < m->across * m->down; k++) if (m->block[k]) g_was[i].block[k].ids = ids_of(m->block[k]);
    }
    g_round = 0;                                 // (between two rounds a building may be moved)
}
void (*roads_check)(bool begin);                 // for the bench: is what update() makes the same as the game's?
uint32_t roads_sum(void) {                       // of everything in all maps
    uint32_t sum = 0;
    for (int i = 0; i < MAPS; i++) {
        const Map *m = map_number(i);
        for (int k = 0; m && k < m->across * m->down; k++) if (m->block[k]) sum = (sum ^ sum_of(m->block[k], sizeof(Block))) * 16777619u;
        if (m) sum = ((sum ^ m->kinds) * 16777619u ^ (uint32_t)m->roads) * 16777619u;
    }
    return sum;
}
static void make_maps(int all) {
    if (g_waits) { g_waiting++; return; }
    g_maps_made++;
    uint64_t from = work_begin();
    const bool part = all && update_all();
    LOGD("roads", "%s: %d places changed, %u us", part ? "in part" : "all", g_changed.n, (unsigned)(plat_us() - from));
    if (part) {
        if (roads_check) { roads_check(true); make_all(all); roads_check(false); }
    } else {
        make_all(all);
        if (all) look_at_buildings();
    }
    work_end(WORK_MAPS, from, 0);
}
static int move_list(void *town, const uint32_t *const *numbers) {
    g_waits = true;
    g_waiting = 0;
    int answer = g_move_list(town, numbers);
    g_waits = false;
    if (g_waiting) make_maps(1);
    LOGI("town", "%d buildings belong to Krustyland, the second land", (int)(numbers[1] - numbers[0]));
    return answer;
}

// How the functions replaced here begin: push {...}; add fp, sp, #n; sub sp, sp, #n
static const struct { uint32_t at, code[3]; void *ours, **theirs; } g_places[] = {
    { 0x105aca0u, { 0xe92d4c70u, 0xe28db010u, 0xe24dd020u }, (void *)make_maps, (void **)&g_make_maps },
    { 0x10707c4u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u }, (void *)mark_kinds, (void **)&g_mark_kinds },
    { 0x106f5f0u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u }, (void *)put_building, (void **)&g_put_building },
    { 0x100a140u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd02cu }, (void *)move_list, (void **)&g_move_list },
    { 0x5d3fb8u, { 0xe92d4830u, 0xe28db008u, 0xe24dd0b8u }, (void *)road_price, (void **)&g_price } };
enum { PLACES = sizeof g_places / sizeof *g_places };

void roads_apply(const SoModule *m) {
    if (!m) return;
    bool same = true;
    for (int i = 0; i < PLACES; i++) same = same && !memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code);
    g_base = m->base;
    for (int i = 0; same && i < PLACES; i++) same = (*g_places[i].theirs = so_hook_keep(m->base + g_places[i].at, g_places[i].ours)) != NULL;
    static const uint32_t after_code[4] = { 0xe59f006cu, 0xe79f0000u, 0xe3500000u, 0x0a000009u };
    g_after_known = same && !memcmp((const void *)(m->base + 0x105af20u), after_code, sizeof after_code);
    if (same) LOGI("patch", "faster road maps%s", g_after_known ? ", and only where something changed" : "");
    else LOGW("patch", "the road maps are made the slow way: the library is not the one it was written for");
}
