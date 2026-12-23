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
#include "roads.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include <stddef.h>
#include <string.h>

// ---- the game's map ------------------------------------------------------------------------------------------------------
typedef struct { int32_t id; uint16_t flags, unused; } Piece;
enum { JOINED = 15, ROAD = 16, EDGE = 32, SOLID = ROAD | EDGE, PASSING = 0x3c0 };    // flags. JOINED: to which of its four neighbours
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
static void mark_kinds(Map *m, int buildings) {
    if (buildings || !known(m)) { g_mark_kinds(m, buildings); return; }
    const Pictures p = { PICTURES(m, 1), PICTURES(m, 2) };
    m->kinds = 0;
    m->roads = 0;
    for (int by = 0; by < m->down; by++) {
        for (int bx = 0; bx < m->across; bx++) {
            Block *b = m->block[by * m->across + bx];
            if (!b) continue;
            memset(b->corner, 0, sizeof b->corner);
            const int left = (bx + m->left) * 4, top = (by + m->top) * 4;
            const Block *o;
            int kind;
            bool bare = one_area(m->areas, left * 4, top * 4, 16, &kind);    // most of them: land without any piece
            if (bare) bare = !(flags_in(b) & SOLID) && !(m->over && (o = block_at(m->over, left >> 2, top >> 2)) && (flags_in(o) & ROAD));
            if (bare) m->kinds |= bit(kind);
            for (int k = 0; k < 16; k++) {
                Piece *piece = &b->piece[k / 4][k % 4];
                piece->flags &= (uint16_t)~PASSING;
                if (!bare) m->kinds |= kinds_of(m, &p, left + k % 4, top + k / 4);
                piece->id = -1;
                m->roads += (piece->flags & ROAD) != 0;
            }
        }
    }
}

// ---- the buildings on it ------------------------------------------------------------------------------------------------------
// What the game's own function looks at (0x106f5f0): the corners from a building's place on. It only does something where
// there is a piece. A building is asked for once for each of the ten maps: how big it is, is kept for the next.
typedef struct { const uintptr_t *functions; } Building;
enum { DO_PLACE = 28 };

static unsigned g_round;                         // goes up with each time that all buildings are looked at
static void put_building(Map *m, void *building) {
    static struct { const Building *b; unsigned round; int row, column; float wide, deep; } last;
    const Building *b = building;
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

// ---- all ten ------------------------------------------------------------------------------------------------------------------
static bool g_waits;                             // move_list() is at work
static int g_waiting;
static unsigned g_rounds;

static void make_maps(int all) {
    if (g_waits) { g_waiting++; return; }
    uint64_t from = work_begin();
    if (!++g_rounds) g_rounds = 1;
    g_round = g_rounds;
    g_make_maps(all);
    g_round = 0;                                 // (between two rounds a building may be moved)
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
    { 0x100a140u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd02cu }, (void *)move_list, (void **)&g_move_list } };
enum { PLACES = sizeof g_places / sizeof *g_places };

void roads_apply(const SoModule *m) {
    if (!m) return;
    bool same = true;
    for (int i = 0; i < PLACES; i++) same = same && !memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code);
    g_base = m->base;
    for (int i = 0; same && i < PLACES; i++) same = (*g_places[i].theirs = so_hook_keep(m->base + g_places[i].at, g_places[i].ours)) != NULL;
    if (same) LOGI("patch", "faster road maps");
    else LOGW("patch", "the road maps are made the slow way: the library is not the one it was written for");
}
