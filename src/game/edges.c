// The edges of the town: hills, woods and water along all four sides.
//
// They are drawn whole in every frame, 130 pictures with 9000 corners, wherever the player is. In a big town nearly always all of them lie outside the
// screen, and still they were a third of all that was drawn. Here a piece that can't be seen is left out.
//
// How big a piece is isn't written anywhere: it is an animation of some parts. So each is drawn once, and then its corners tell how far it reaches.
#include "edges.h"
#include "view.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <math.h>
#include <stdbool.h>
#include <string.h>

typedef struct Animation Animation;
typedef struct {
    const uintptr_t *functions;
    float at[16];                                // row after row; the last of each row: where it is
    uint8_t a[92];
    Animation **begin, **end;                    // of what is drawn there
    uint8_t b[12];
    float more[3];                               // added to where it is
} Piece;
typedef struct { const uintptr_t *functions; } Corners;
struct Animation {
    const uintptr_t *functions;
    uint8_t a[24];
    Corners *corners;                            // x y z, two or three more for each
    uint8_t b[4];
    struct { uint8_t a[80]; bool coloured; } *kind;
    uint8_t c[8];
    struct { uint32_t a; struct { const uint16_t *begin, *end; } **steps; } *all;
    uint8_t d[20];
    int step;
};
_Static_assert((offsetof(Piece, begin) == 160 && offsetof(Piece, more) == 180 && offsetof(Animation, corners) == 28 && offsetof(Animation, kind) == 36 &&
                offsetof(Animation, all) == 48 && offsetof(Animation, step) == 72) || sizeof(void *) != 4, "the game's layout");
enum { DO_DRAW = 3, DO_READ = 22, KNOWN = 32 };
static struct { const Piece *of; const Animation *animation; int step; float reach; } g_known[KNOWN];
static uintptr_t g_draw_animation;
static bool g_at_edges;

static void (*g_edges)(void *land, void *what);
static void (*g_draw)(Piece *p);

static float reach_of(const Animation *a) {      // 0: it isn't clear
    if (a->functions[DO_DRAW] != g_draw_animation || !a->corners || !a->all || !a->kind) return 0;
    const uint16_t *begin = a->all->steps[a->step]->begin, *end = a->all->steps[a->step]->end;
    const int corners = (int)(end - begin) / 2 * 4, step = a->kind->coloured ? 6 : 5;
    const float *c = NULL;
    ((void (*)(Corners *, const float **))a->corners->functions[DO_READ])(a->corners, &c);
    float most = 0;
    for (int i = 0; c && i < corners; i++, c += step) most = fmaxf(most, c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    return sqrtf(most);
}
static void draw(Piece *p) {
    if (!g_at_edges || p->end - p->begin != 1 || !*p->begin) { g_draw(p); return; }
    const Animation *a = *p->begin;
    int i = 0;
    while (i < KNOWN && g_known[i].of && g_known[i].of != p) i++;
    if (i == KNOWN) memset(g_known, 0, sizeof g_known), i = 0;
    if (g_known[i].of == p && g_known[i].animation == a && g_known[i].step == a->step && g_known[i].reach > 0) {
        const float *m = p->at;
        float grown = 0;                         // by its matrix
        for (int k = 0; k < 3; k++) grown = fmaxf(grown, m[k] * m[k] + m[k + 4] * m[k + 4] + m[k + 8] * m[k + 8]);
        const float reach = g_known[i].reach * sqrtf(grown) + fabsf(m[7] + p->more[1]);
        if (view_misses(&(Stand){ m[3] + p->more[0], m[11] + p->more[2], reach, reach })) return;
        g_draw(p);
        return;
    }
    g_draw(p);
    g_known[i].of = p;
    g_known[i].animation = a;
    g_known[i].step = a->step;
    g_known[i].reach = reach_of(a);
}
static void edges(void *land, void *what) {
    g_at_edges = true;
    g_edges(land, what);
    g_at_edges = false;
}

#define EDGES 0x100da44u
#define DRAW 0x101bb78u
#define DRAW_ANIMATION 0x13480e0u
void edges_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { EDGES, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd0b4u, 0xe1a04000u } }, { DRAW, { 0xe92d4df0u, 0xe28db018u, 0xe24dd048u, 0xe1a04000u } },
        { DRAW_ANIMATION, { 0xe92d4c70u, 0xe28db010u, 0xe24dd018u, 0xe1a04000u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "the edges of the town are drawn in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_draw_animation = m->base + DRAW_ANIMATION;
    g_edges = (void (*)(void *, void *))so_hook_keep(m->base + EDGES, (void *)edges);
    g_draw = (void (*)(Piece *))so_hook_keep(m->base + DRAW, (void *)draw);
    LOGI("patch", "edges of the town that nobody sees aren't drawn");
}
