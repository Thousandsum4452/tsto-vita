// Layers of the ground.
//
// Roads, rivers, pavements and the like are layers of 64x64 tiles each. In every frame the game goes through all 4,096 places of every layer to draw the
// tiles that are in the picture. In most layers there is none at all, in the others a few hundred: half a millisecond a layer, nine times a frame.
// A layer only changes when it is made anew, so where there are tiles is looked up once for each time, and the loop goes from one to the next.
#include "tiles.h"
#include "squares.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

enum { TILES = 64 * 64, LAYERS = 24 };
typedef struct { void *tile, *count; } Tile;
typedef struct { uint8_t a[16]; bool hidden; uint8_t b[3]; const Tile *tiles; } Layer;
_Static_assert(offsetof(Layer, hidden) == 16 && (offsetof(Layer, tiles) == 20 || sizeof(void *) != 4), "the game's layout");
typedef struct { const Layer *of; const Tile *tiles; uint32_t round; int n; uint16_t at[TILES]; } Known;
static Known *g_known[LAYERS], *g_now;           // g_now: of the layer that is being drawn
static uint32_t g_round = 1;                     // one more each time a layer is made
static const Layer *g_layer;
static int g_next;
static void (*g_draw)(Layer *l);
static void (*g_make)(Layer *l, void *a, void *b, void *c);

static Known *known(const Layer *l) {
    static int next;
    Known *k = NULL;
    for (int i = 0; i < LAYERS && !k; i++) if (g_known[i] && g_known[i]->of == l) k = g_known[i];
    if (k && k->tiles == l->tiles && k->round == g_round) return k;
    if (!k) {
        next = (next + 1) % LAYERS;
        if (!g_known[next]) g_known[next] = malloc(sizeof *k);
        if (!(k = g_known[next])) return NULL;
    }
    k->of = l;
    k->tiles = l->tiles;
    k->round = g_round;
    k->n = 0;
    for (int i = 0; i < TILES; i++) if (l->tiles[i].tile) k->at[k->n++] = (uint16_t)i;
    return k;
}
static int next_tile(int after) {                // called by the game's loop. -1: that was the last one
    const Known *k = g_now;
    if (!k) { while (++after < TILES) if (g_layer->tiles[after].tile) return after; return -1; }
    while (g_next < k->n) { const int i = k->at[g_next++]; if (g_layer->tiles[i].tile) return i; }
    return -1;
}
static void draw(Layer *l) {
    if (l->hidden || !l->tiles) return;
    g_layer = l;
    g_now = known(l);
    g_next = 0;
    if (!g_now || g_now->n) g_draw(l);
}
static void make(Layer *l, void *a, void *b, void *c) {
    if (!squares_begin(l)) return;
    g_round++;
    g_make(l, a, b, c);
    squares_end(l);
}

#define DRAW 0x10e1c6cu
#define MAKE 0x10e0eecu
#define FIRST 0x10e1cd8u                         // in the drawing: r9 = 0, the number of the first tile
#define ENTER 0x10e1d04u                         // into the loop
#define LOOP 0x10e1d1cu                          // the next number, and is there a tile?
#define OUT 0x10e1c90u
#define FOUND 0x10e1d38u
static uint32_t jump(uint32_t kind, uint32_t from, uint32_t to) { return kind | ((to - from - 8) >> 2 & 0xffffffu); }
void tiles_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { DRAW, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b04u } }, { MAKE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd05cu, 0xe1a08000u } },
        { FIRST, { 0xe3a09000u, 0xe79f1001u, 0xe590007cu, 0xe58da00cu } }, { ENTER, { 0xea000007u, 0xe59d0010u, 0xe1a01007u, 0xeb09a480u } }, { LOOP, { 0xe2899001u, 0xe3590a01u, 0x0affffd9u, 0xe59a0014u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "empty layers of the ground are gone through in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_make = (void (*)(Layer *, void *, void *, void *))so_hook_keep(m->base + MAKE, (void *)make);
    g_draw = (void (*)(Layer *))so_hook_keep(m->base + DRAW, (void *)draw);
    const uint32_t first = 0xe3e09000u /* mvn r9, #0 */, enter = jump(0xea000000u, ENTER, LOOP),
                   loop[7] = { 0xe1a00009u /* mov r0, r9 */, 0xe59fc00cu /* ldr ip, [pc, #12] */, 0xe12fff3cu /* blx ip */, 0xe1b09000u /* movs r9, r0 */,
                               jump(0x4a000000u /* bmi */, LOOP + 16, OUT), jump(0xea000000u, LOOP + 20, FOUND), (uint32_t)(uintptr_t)next_tile };
    plat_code_write((void *)(m->base + FIRST), &first, sizeof first);
    plat_code_write((void *)(m->base + ENTER), &enter, sizeof enter);
    plat_code_write((void *)(m->base + LOOP), loop, sizeof loop);
    plat_flush_code((void *)(m->base + FIRST), LOOP + sizeof loop - FIRST);
    LOGI("patch", "the ground is drawn from tile to tile");
}
