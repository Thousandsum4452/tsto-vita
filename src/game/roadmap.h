#pragma once
// The game's maps of roads, rivers and paths, as they lie in its memory (roads.c, roadtool.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { int32_t id; uint16_t flags, unused; } Piece;
enum { JOINED = 15, ROAD = 16, EDGE = 32, SOLID = ROAD | EDGE, PASSING = 0x3c0, BY_BUILDINGS = 0x7c0 };    // flags. JOINED: to which of its four neighbours
typedef struct { Piece piece[4][4]; uint8_t corner[16][16]; } Block;
typedef struct { int32_t kind, left, right, top, end; } Area;                  // in corners; the first that has a place counts
typedef struct Areas { int32_t otherwise; const Area *first, *last; } Areas;
typedef struct Map {
    const uintptr_t *functions;
    uint32_t a;
    struct { char *text; uint8_t last, own[7]; } name;                       // a short text lies in it, at `own`, and `text` says so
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
_Static_assert(offsetof(Block, corner) == 128 && offsetof(Map, name) == 8 && offsetof(Map, across) == 20 && offsetof(Map, edge_style) == 40 && offsetof(Map, road_kind) == 60 &&
               offsetof(Map, road_style) == 104 && offsetof(Map, size) == 144 && offsetof(Map, areas) == 164 && offsetof(Map, over) == 172 &&
               offsetof(Map, roads) == 180, "the game's layout");

static inline const Block *block_at(const Map *m, int x, int y) {                   // NULL: none there
    x -= m->left;
    y -= m->top;
    return x < 0 || y < 0 || x >= m->across || y >= m->down ? NULL : m->block[y * m->size[0] + x];
}
static inline const Piece *piece_at(const Map *m, int x, int y) {                   // counted in pieces
    const Block *b = block_at(m, x >> 2, y >> 2);
    return b ? &b->piece[y & 3][x & 3] : NULL;
}
static inline unsigned flags_in(const Block *b) {                                   // of all its pieces together
    unsigned f = 0;
    for (int k = 0; k < 16; k++) f |= b->piece[k / 4][k % 4].flags;
    return f;
}
static inline unsigned flags_at(const Map *m, int x, int y) {
    const Piece *p = piece_at(m, x, y), *o;
    if (!p) return 0;
    unsigned f = p->flags;
    if (m->over && (o = piece_at(m->over, x, y))) f |= o->flags & (ROAD | JOINED);
    return f;
}
