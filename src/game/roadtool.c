// Laying roads, pavements and paths without waiting.
//
// With every piece that is put down the game goes through the whole town a dozen times, though one piece changed: half a second on a Vita, so every other press of
// the D-pad was lost. And in every frame, piece or not, it makes a picture of all the roads there are, to lay it over them. Here everything comes out as before, but:
//
// 1. Which piece is joined to which (0x1056dcc, and 0x10568b0 for the loose ends; six times through the map) is written anew, without a dozen calls for each piece.
// 2. Some of the game's functions only go through a map's blocks, and leave out those that aren't there. They get the same map without the blocks
//    that make no difference: those where nothing is new (merge, and the price in roads.c), or nothing can be seen (paint, outline).
// 3. Seven times it asks each building whether it stands on the piece's square. Their places are looked up once, and it only gets the few that are near.
// 4. The boardwalk, and with it the order in which the whole town is drawn, is only made anew when a piece of it is another one.
#include "roadtool.h"
#include "groups.h"
#include "view.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include <string.h>

static uintptr_t g_base;
#define VIRTUAL(object, n, type) ((type)(*(const uintptr_t *const *)(const void *)(object))[n])

// ---- maps with less in them --------------------------------------------------------------------------------------------------------
enum { MOST_BLOCKS = 64 * 128, AHEAD = 4 };
typedef struct { Map map; Block *block[MOST_BLOCKS]; } Less;
static bool can_be_less(const Map *m) { return roads_known(m) && m->across * m->down <= MOST_BLOCKS; }
static const Map *less(Less *l, const Map *m) {  // its blocks are still to be chosen
    l->map = *m;
    l->map.block = l->block;
    if (m->name.text == (const char *)m->name.own) l->map.name.text = (char *)l->map.name.own;      // (or the game takes it for a long one somewhere else, and copies who knows what)
    return &l->map;
}
static void fetch_soon(const Map *m, int k) {    // (each block lies somewhere else in the memory)
    const Block *soon = k + AHEAD < m->across * m->down ? m->block[k + AHEAD] : NULL;
    if (soon) for (int i = 0; i < 4; i++) __builtin_prefetch(soon->piece[i]);
}
static bool has_pieces(const Block *b) { return b && (flags_in(b) & SOLID); }

const Map *roadtool_other_than(const Map *m, const Map *real) {
    static Less l;
    if (!can_be_less(m) || !roads_known(real)) return m;
    const Map *answer = less(&l, m);
    for (int k = 0; k < m->across * m->down; k++) {
        const Block *b = m->block[k];
        fetch_soon(m, k);
        l.block[k] = NULL;
        if (!has_pieces(b)) continue;
        const int x = (m->left + k % m->across) * 4, y = (m->top + k / m->across) * 4;
        bool other = !block_at(real, x >> 2, y >> 2);
        for (int i = 0; i < 16 && !other; i++) other = (b->piece[i / 4][i % 4].flags ^ flags_at(real, x + i % 4, y + i / 4)) & SOLID;
        if (other) l.block[k] = m->block[k];
    }
    return answer;
}

// 0x1057a54: two maps together become a third, and which squares have something is written down
typedef struct { void *first, *last, *room; } Squares;
static int (*g_merge)(Map *to, const Map *a, const Map *b, Squares *squares);
static int merge(Map *to, const Map *a, const Map *b, Squares *squares) {
    static Less la, lb;
    bool same = can_be_less(a) && can_be_less(b) && roads_known(to) && a->across == b->across && a->down == b->down && a->left == b->left && a->top == b->top;
    for (int k = 0; same && k < a->across * a->down; k++) same = !a->block[k] == !b->block[k];
    if (!same) return g_merge(to, a, b, squares);
    const Map *less_a = less(&la, a), *less_b = less(&lb, b);
    for (int k = 0; k < a->across * a->down; k++) {
        la.block[k] = a->block[k];
        lb.block[k] = b->block[k];
        fetch_soon(a, k);
        fetch_soon(b, k);
        Block *t = (Block *)(uintptr_t)block_at(to, a->left + k % a->across, a->top + k / a->across);
        if (!t || !a->block[k] || has_pieces(t) || has_pieces(b->block[k])) continue;
        for (int i = 0; i < 16; i++) {           // (nothing new in all of it: the third map gets what the first has)
            Piece *p = &t->piece[i / 4][i % 4];
            const unsigned f = a->block[k]->piece[i / 4][i % 4].flags, both = (f & SOLID) == SOLID ? 0 : f & SOLID;
            p->flags = (uint16_t)((p->flags & ~(SOLID | JOINED)) | both | (both & ROAD ? f & JOINED : 0));
        }
        la.block[k] = lb.block[k] = NULL;
    }
    return g_merge(to, less_a, less_b, squares);
}

// 0x105ba00 and 0x105d394: the picture that is laid over the roads, and the line around them, one colour for all. Both are made in every frame, so only the
// part of the town that is on the screen has to be in them
typedef SFP void (*Paint)(const Map *, const float *, float);
static Paint g_paint, g_outline;
#define CORNER_OF 0x105c528u                     // void (float out[3], const int square[2])
static bool on_the_screen(int bx, int by) {
    float c[2][3];
    for (int i = 0; i < 2; i++) ((void (*)(float *, const int *))(g_base + CORNER_OF))(c[i], (const int[2]){ (bx + i) * 4, (by + i) * 4 });
    return !view_misses(&(Stand){ (c[0][0] + c[1][0]) / 2, (c[0][2] + c[1][2]) / 2, c[1][0] - c[0][0], 0 });
}
static const Map *seen_part(const Map *m) {
    static Less l;
    if (!can_be_less(m)) return m;
    int left = m->across, right = -1, top = m->down, end = -1;               // of the blocks with something in them that can be seen
    for (int k = 0; k < m->across * m->down; k++) {
        const int x = k % m->across, y = k / m->across;
        fetch_soon(m, k);
        if ((x >= left && x <= right && y >= top && y <= end) || !has_pieces(m->block[k]) || !on_the_screen(m->left + x, m->top + y)) continue;
        if (x < left) left = x;
        if (x > right) right = x;
        if (y < top) top = y;
        if (y > end) end = y;
    }
    less(&l, m);
    if (right < 0) { left = right = top = end = 0; }
    else {                                       // and one more all around: whether there is a line depends on what is beside a piece
        left -= left > 0; top -= top > 0;
        right += right < m->across - 1; end += end < m->down - 1;
    }
    l.map.left += left;
    l.map.top += top;
    l.map.across = right - left + 1;
    l.map.down = end - top + 1;
    l.map.size = &l.map.across;
    l.map.start = &l.map.left;
    for (int y = top; y <= end; y++) for (int x = left; x <= right; x++) l.block[(y - top) * l.map.across + x - left] = m->block[y * m->across + x];
    return &l.map;
}
static SFP void paint(const Map *m, const float *colour, float wider) { g_paint(seen_part(m), colour, wider); }
static SFP void outline(const Map *m, const float *colour, float wide) { g_outline(seen_part(m), colour, wide); }

// ---- which piece is joined to which --------------------------------------------------------------------------------------------------
enum { X_ON = 1, X_BACK = 2, Y_BACK = 4, Y_ON = 8 };                         // JOINED: the neighbour at x + 1, x - 1, y - 1, y + 1
static Piece *own(const Map *m, int x, int y) { return (Piece *)(uintptr_t)piece_at(m, x, y); }
static bool is_road(const Map *m, int x, int y) { return piece_at(m, x, y) && (flags_at(m, x, y) & ROAD); }
static void set(const Map *m, int x, int y, unsigned joined, bool on) {
    Piece *p = own(m, x, y);
    if (p->flags & ROAD) p->flags = (uint16_t)(on ? p->flags | joined : p->flags & ~joined);
}
// Does anything have to be done for this block? Only roads are joined; the other map's count as well
static bool has_roads(const Map *m, int k) {
    const Block *b = m->block[k], *o = m->over ? block_at(m->over, m->left + k % m->across, m->top + k / m->across) : NULL;
    return b && ((flags_in(b) | (o ? flags_in(o) : 0)) & ROAD);
}
// 0x1056dcc: a neighbour that isn't there isn't joined; one that is joined back is
static void settle(const Map *m, int x, int y, unsigned f, unsigned joined, int nx, int ny, unsigned back) {
    if (!(f & joined)) return;
    if (!is_road(m, nx, ny)) set(m, x, y, joined, false);
    else if (flags_at(m, nx, ny) & back) set(m, x, y, joined, true);
}
static void (*g_settle_all)(Map *);
static void settle_all(Map *m) {
    if (!roads_known(m)) { g_settle_all(m); return; }
    for (int k = 0; k < m->across * m->down; k++) {
        fetch_soon(m, k);
        if (!has_roads(m, k)) continue;
        for (int i = 0; i < 16; i++) {
            const int x = (m->left + k % m->across) * 4 + i % 4, y = (m->top + k / m->across) * 4 + i / 4;
            const unsigned f = flags_at(m, x, y);
            if (!(f & ROAD)) continue;
            settle(m, x, y, f, Y_ON, x, y + 1, Y_BACK);
            settle(m, x, y, f, Y_BACK, x, y - 1, Y_ON);
            settle(m, x, y, f, X_ON, x + 1, y, X_BACK);
            settle(m, x, y, f, X_BACK, x - 1, y, X_ON);
        }
    }
}
// 0x10568b0: a road that ends goes on to what is behind its end, or else to both sides
static bool join(const Map *m, int x, int y, int nx, int ny) {
    if (!is_road(m, x, y) || !is_road(m, nx, ny)) return false;
    if (x == nx) { set(m, x, y < ny ? y : ny, Y_ON, true); set(m, x, y < ny ? ny : y, Y_BACK, true); }
    else { set(m, x < nx ? x : nx, y, X_ON, true); set(m, x < nx ? nx : x, y, X_BACK, true); }
    return true;
}
static void (*g_go_on)(Map *);
static void go_on(Map *m) {
    if (!roads_known(m)) { g_go_on(m); return; }
    for (int k = 0; k < m->across * m->down; k++) {
        fetch_soon(m, k);
        if (!has_roads(m, k)) continue;
        for (int i = 0; i < 16; i++) {
            const int x = (m->left + k % m->across) * 4 + i % 4, y = (m->top + k / m->across) * 4 + i / 4;
            const unsigned f = flags_at(m, x, y), only = f & JOINED;
            if (!(f & ROAD) || !(only == X_ON || only == X_BACK || only == Y_BACK || only == Y_ON)) continue;
            const int dx = only == X_ON ? -1 : only == X_BACK ? 1 : 0, dy = only == Y_ON ? -1 : only == Y_BACK ? 1 : 0;
            if (join(m, x, y, x + dx, y + dy)) continue;
            if (dx) { join(m, x, y, x, y + 1); join(m, x, y, x, y - 1); }
            else { join(m, x, y, x + 1, y); join(m, x, y, x - 1, y); }
        }
    }
}

// ---- what stands on a square ------------------------------------------------------------------------------------------------------------
enum { DO_FIRST = 14, DO_END = 15, DO_PLACE = 28 };
typedef struct { void *b; int16_t row, end, left, right; } Stands;           // in corners, four to a square
static Stands *g_stands;
static int g_room, g_n;                             // -1: not looked up for this piece yet
static const void *g_of;
static unsigned g_laying;                        // the number of the piece the tool puts down right now, or 0: until it is done no building goes anywhere
static int look_up(const void *list) {
    Places all;
    VIRTUAL(list, DO_FIRST, void (*)(Place *, const void *))(&all.begin, list);
    VIRTUAL(list, DO_END, void (*)(Place *, const void *))(&all.end, list);
    const int most = places_count(&all);
    if (most > g_room) {
        heap_give(g_stands);
        g_room = most + most / 8;
        if (!(g_stands = heap_take((size_t)g_room * sizeof *g_stands))) { g_room = 0; return -1; }
    }
    Place at = all.begin;
    int n = 0;
    while (n < most) {
        void *b = *at.at;
        float place[8];
        int row, column;
        VIRTUAL(b, DO_PLACE, void (*)(float *, const void *))(place, b);
        ((void (*)(const float *, int *, int *))(g_base + 0xf809a8u))(place, &row, &column);
        const float deep = ((SFP float (*)(const void *))(g_base + 0x10bd5b8u))(b), wide = ((SFP float (*)(const void *))(g_base + 0x10b5160u))(b);
        g_stands[n++] = (Stands){ b, (int16_t)row, (int16_t)((float)row + deep + 1), (int16_t)((float)column - wide - 1), (int16_t)column };
        if (++at.at == at.last) { at.at = at.first = *++at.block; at.last = at.at + BLOCK; }
    }
    return n;
}
// A list of the game's kind with only those near the square; the game's function looks at them closely
typedef struct { const uintptr_t *functions; void *it[BLOCK]; void **blocks[1]; int n; } Few;
static void few_first(Place *p, Few *f) { *p = (Place){ f->it, f->it, f->it + BLOCK, f->blocks }; }
static void few_end(Place *p, Few *f) { *p = (Place){ f->it + f->n, f->it, f->it + BLOCK, f->blocks }; }
static const void *near_ones(const void *list, int x, int y) {
    static uintptr_t functions[DO_END + 1];
    static Few few;
    enum { MORE = 8 };                           // corners around it: two squares, more than any of the three functions wants
    if (!g_laying) return list;
    if (g_n < 0 || g_of != list) { g_n = look_up(list); g_of = list; }
    if (g_n < 0) return list;
    few.n = 0;
    for (int i = 0; i < g_n; i++) {
        const Stands *s = &g_stands[i];
        if (s->row > x * 4 + 4 + MORE || s->end < x * 4 - MORE || s->left > y * 4 + 4 + MORE || s->right < y * 4 - MORE) continue;
        if (few.n == BLOCK - 1) return list;
        few.it[few.n++] = s->b;
    }
    functions[DO_FIRST] = (uintptr_t)few_first;
    functions[DO_END] = (uintptr_t)few_end;
    few.functions = functions;
    few.blocks[0] = few.it;
    return &few;
}
typedef void (*Find)(const void *list, const Map *m, int x, int y, void *found);
static Find g_on_it, g_touching, g_exactly;
static void on_it(const void *list, const Map *m, int x, int y, void *found) { g_on_it(near_ones(list, x, y), m, x, y, found); }
static void touching(const void *list, const Map *m, int x, int y, void *found) { g_touching(near_ones(list, x, y), m, x, y, found); }
static void exactly(const void *list, const Map *m, int x, int y, void *found) { g_exactly(near_ones(list, x, y), m, x, y, found); }

unsigned roadtool_puts_down(void) { return g_laying; }
static int (*g_put_down)(void *, int, int, int);
static int put_down(void *tool, int a, int b, int c) {
    static unsigned pieces;
    if (!++pieces) pieces = 1;
    g_laying = pieces;
    g_n = -1;
    const int answer = g_put_down(tool, a, b, c);
    g_laying = 0;
    return answer;
}

// 0x107077c: with the tick at the end, for each building that a new piece touches: its squares on all ten maps, and for each square every building of the town was asked
// (half of the second that this took in the biggest town). Nothing is moved while one building is done, so their places are looked up once for it
static void (*g_put_on_maps)(void *);
static void put_on_maps(void *building) {
    const unsigned was = g_laying;
    if (!was) { g_laying = 1; g_n = -1; }
    g_put_on_maps(building);
    g_laying = was;
}

// ---- the boardwalk ------------------------------------------------------------------------------------------------------------------------
static bool g_showing;                           // the tool shows what it has put down
static void (*g_boardwalk)(const Map *const *drawer);
static void boardwalk(const Map *const *drawer) {
    static struct { const void *drawer; const Map *map; uint32_t pieces; } last;
    const Map *m = drawer[1];                    // (it looks at the pieces' flags, and at nothing else)
    const bool simple = roads_known(m) && !m->over;
    uint32_t sum = 2166136261u;
    for (int k = 0; simple && k < m->across * m->down; k++) {
        fetch_soon(m, k);
        for (int i = 0; m->block[k] && i < 16; i++) sum = (sum ^ m->block[k]->piece[i / 4][i % 4].flags) * 16777619u;
    }
    if (g_showing && simple && last.drawer == drawer && last.map == m && last.pieces == sum) return;
    last.drawer = simple ? drawer : NULL;
    last.map = m;
    last.pieces = sum;
    g_boardwalk(drawer);
}
static void (*g_show)(void *);
static void show(void *tool) {
    g_showing = true;
    g_show(tool);
    g_showing = false;
}

static const struct { uint32_t at, code[3]; void *ours, **theirs; } g_places[] = {
    { 0x1056dccu, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd034u }, (void *)settle_all, (void **)&g_settle_all },
    { 0x10568b0u, { 0xe92d4bf0u, 0xe28db018u, 0xe24dd028u }, (void *)go_on, (void **)&g_go_on },
    { 0x1057a54u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd064u }, (void *)merge, (void **)&g_merge },
    { 0x105ba00u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u }, (void *)paint, (void **)&g_paint },
    { 0x105d394u, { 0xe92d4800u, 0xe1a0b00du, 0xe24dd018u }, (void *)outline, (void **)&g_outline },
    { 0x106fbbcu, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd04cu }, (void *)on_it, (void **)&g_on_it },
    { 0x106fdecu, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd04cu }, (void *)touching, (void **)&g_touching },
    { 0x106f108u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd02cu }, (void *)exactly, (void **)&g_exactly },
    { 0x107077cu, { 0xe92d4830u, 0xe28db008u, 0xe24dd010u }, (void *)put_on_maps, (void **)&g_put_on_maps },
    { 0x5d6050u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd0a4u }, (void *)put_down, (void **)&g_put_down },
    { 0x5d715cu, { 0xe92d48f0u, 0xe28db010u, 0xe24dd008u }, (void *)show, (void **)&g_show },
    { 0xdb5a18u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u }, (void *)boardwalk, (void **)&g_boardwalk } };
enum { PLACES = sizeof g_places / sizeof *g_places };

void roadtool_apply(const SoModule *m) {
    if (!m) return;
    bool same = true;
    for (int i = 0; i < PLACES; i++) same = same && !memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code);
    g_base = m->base;
    for (int i = 0; same && i < PLACES; i++) same = (*g_places[i].theirs = so_hook_keep(m->base + g_places[i].at, g_places[i].ours)) != NULL;
    if (same) LOGI("patch", "faster laying of roads");
    else LOGW("patch", "roads are laid the slow way: the library is not the one it was written for");
}
