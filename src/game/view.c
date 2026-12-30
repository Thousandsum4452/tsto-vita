// What of the town is on the screen.
//
// The game asks every building and every sign by itself whether it is to be seen, a microsecond or more each. But the town is a plane that is looked at
// from one side: three places on the screen say where every other one is, and then it is a handful of multiplications.
#include "view.h"
#include "../core/log.h"
#include <math.h>
#include <string.h>

typedef struct { float x, up, y; } Ground;                                   // the game's: up is up
static void (*g_ground_at)(Ground *out, const float place[2]);              // what the screen shows there
static float g_w, g_h;
static struct {
    bool known, right, moved;                    // moved: since the frame before
    float x, y;                                  // what the upper left corner shows
    float ax, ay, bx, by;                        // one to x and one to y in the town, on the screen
    float across, down, up;                      // something one big in all directions reaches so far
} g_view;
enum { EDGE = 110 };                             // the size of a sign, and how far the map may move in a frame

static void look(void) {
    static const float at[3][2] = { { 0, 0 }, { 100, 0 }, { 0, 100 } };
    Ground o[3];
    const float before[6] = { g_view.x, g_view.y, g_view.ax, g_view.bx, g_view.ay, g_view.by };
    g_view.known = true;
    for (int i = 0; i < 3; i++) g_ground_at(&o[i], at[i]);
    const float ax = o[1].x - o[0].x, ay = o[1].y - o[0].y, bx = o[2].x - o[0].x, by = o[2].y - o[0].y, all = ax * by - ay * bx;
    g_view.right = fabsf(all) >= 1e-6f;
    g_view.moved = true;
    if (!g_view.right) return;
    g_view.x = o[0].x;
    g_view.y = o[0].y;
    g_view.ax = by / all * 100;
    g_view.bx = -bx / all * 100;
    g_view.ay = -ay / all * 100;
    g_view.by = ax / all * 100;
    const float one2 = g_view.ax * g_view.ax + g_view.bx * g_view.bx, flat2 = g_view.ay * g_view.ay + g_view.by * g_view.by;     // seen from the side it is flatter
    g_view.across = fabsf(g_view.ax) + fabsf(g_view.bx);
    g_view.down = fabsf(g_view.ay) + fabsf(g_view.by);
    g_view.up = sqrtf(fmaxf(one2 - flat2, 0));
    const float now[6] = { g_view.x, g_view.y, g_view.ax, g_view.bx, g_view.ay, g_view.by };
    g_view.moved = memcmp(before, now, sizeof now) != 0;
}

bool view_misses(const Stand *s) {
    if (!g_ground_at) return false;
    if (!g_view.known) look();
    if (!g_view.right) return false;
    const float gx = s->x - g_view.x, gy = s->z - g_view.y, sx = gx * g_view.ax + gy * g_view.bx, sy = gx * g_view.ay + gy * g_view.by;
    const float side = s->wide * g_view.across + EDGE, down = s->wide * g_view.down + EDGE;
    return sx < -side || sx > g_w + side || sy < -down || sy > g_h + down + s->high * g_view.up;
}
bool view_where(float x, float z, float *on_x, float *on_y) {
    if (!g_ground_at) return false;
    if (!g_view.known) look();
    const float gx = x - g_view.x, gy = z - g_view.y;
    *on_x = gx * g_view.ax + gy * g_view.bx;
    *on_y = gx * g_view.ay + gy * g_view.by;
    return g_view.right;
}
bool view_moved(void) {
    if (!g_ground_at) return true;
    if (!g_view.known) look();
    return g_view.moved;
}
void view_new_frame(void) { g_view.known = false; }

#define GROUND_AT 0xc83da8u
void view_apply(const SoModule *m, int width, int height) {
    static const uint32_t known[4] = { 0xe92d4c70u, 0xe28db010u, 0xe24dd018u, 0xe1a02001u };
    if (!m) return;
    if (memcmp((const void *)(m->base + GROUND_AT), known, sizeof known)) {
        LOGW("patch", "nobody knows what is on the screen: the library is not the one it was written for");
        return;
    }
    g_w = (float)width;
    g_h = (float)height;
    g_ground_at = (void (*)(Ground *, const float *))(m->base + GROUND_AT);
}
