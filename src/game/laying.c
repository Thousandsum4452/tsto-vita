// Laying roads, pavements and water with the D-pad.
//
// For these the game has a tool of its own: the piece isn't a building that is held (pad.c moves those). First a finger moves one piece over the ground; once that is put down,
// the finger draws the road from there, square to square, and back the way it came makes it shorter. So a press of the D-pad is a finger on the next square. Up to 0.5.2 it was a
// real tap on the screen, with some frames between one and the next, and whoever was faster than that lost squares. Now the tool is told directly where the finger is,
// as often as there were presses: it draws all of them in one go. For the first piece, squares where none can be are skipped.
#include "laying.h"
#include "view.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

#define TOOL_FRAME 0x5d9498u                     // void (tool): GameState_RoadPlacement looks at the fingers, once a frame. Its squares: from 36 to 40, two ints each
#define CORNER_OF 0x105c528u                     // void (float out[3], const int square[2]): a square of a road is 4 by 4 of the ground's
#define TOOL_FINGER 0x5d9624u                    // void (tool, finger): one finger is somewhere on the screen
typedef struct { int x, y; } Square;
typedef struct { uint8_t a[8]; int x, y; uint8_t b[28]; int id, c, phase; uint8_t d[16]; } Finger;
_Static_assert(offsetof(Finger, id) == 44 && offsetof(Finger, phase) == 52 && sizeof(Finger) == 72, "the game's layout");
enum { AT_ID = 48, AT_DRAWS = 126 };             // of the tool: the finger it goes by; the first piece is put down, and a road is drawn from there
static uintptr_t g_base;
static void (*g_tool_frame)(char *tool), (*g_tool_finger)(char *tool, const Finger *finger);
static char *g_tool;
static int g_seen;                               // so many frames ago the tool was in use
static struct { Square go[32]; int n; uint64_t wait_until; } g_asked;

static bool piece(Square *s) {
    if (!laying()) return false;
    const Square *first = *(const Square **)(void *)(g_tool + 36), *end = *(const Square **)(void *)(g_tool + 40);
    if (!first || end <= first) return false;
    *s = end[-1];
    return true;
}
static void corners(Square s, LayingCorner corner[2]) {
    for (int i = 0; i < 2; i++) {
        const Square at = { s.x + i, s.y + i };
        ((void (*)(LayingCorner *, const Square *))(g_base + CORNER_OF))(&corner[i], &at);
    }
}
static void finger_on(Square s) {
    LayingCorner c[2];
    float x, y;
    corners(s, c);
    if (!view_where((c[0].x + c[1].x) / 2, (c[0].y + c[1].y) / 2, &x, &y)) return;
    Finger f = { .x = (int)floorf(x + 0.5f), .y = (int)floorf(y + 0.5f), .id = *(const int *)(const void *)(g_tool + AT_ID) };
    g_tool_finger(g_tool, &f);
}
static void one_on(Square by) {
    enum { FAR = 6 };                            // so many squares the first piece may jump over
    Square was, now;
    if (!piece(&was)) return;
    for (int i = 1; i <= (g_tool[AT_DRAWS] ? 1 : FAR); i++) {
        finger_on((Square){ was.x + by.x * i, was.y + by.y * i });
        if (!piece(&now) || now.x != was.x || now.y != was.y) return;
    }
}
static void tool_frame(char *tool) {
    g_tool_frame(tool);
    g_tool = tool;
    g_seen = 0;
    if (g_asked.wait_until && (tool[AT_DRAWS] || plat_ms() > g_asked.wait_until)) g_asked.wait_until = 0;
    if (g_asked.wait_until) return;
    for (int i = 0; i < g_asked.n; i++) one_on(g_asked.go[i]);
    g_asked.n = 0;
}

void laying_new_frame(void) { if (g_tool && ++g_seen > 2) { g_tool = NULL; g_asked.n = 0; g_asked.wait_until = 0; } }
bool laying(void) { return g_tool; }
bool laying_draws(void) { return g_tool && g_tool[AT_DRAWS]; }
void laying_go(int dx, int dy) { if (g_asked.n < (int)(sizeof g_asked.go / sizeof *g_asked.go)) g_asked.go[g_asked.n++] = (Square){ dx, dy }; }
void laying_put_down(void) { if (g_tool && !g_tool[AT_DRAWS]) g_asked.wait_until = plat_ms() + 2000; }
bool laying_at(LayingCorner corner[2]) {
    Square s;
    if (!piece(&s)) return false;
    corners(s, corner);
    return true;
}

void laying_apply(const SoModule *m) {
    static const struct { uint32_t at, code[2]; } known[] = { { TOOL_FRAME, { 0xe92d4c70u, 0xe28db010u } }, { CORNER_OF, { 0xed910a00u, 0xeeb13a00u } }, { TOOL_FINGER, { 0xe92d4ff0u, 0xe28db01cu } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("pad", "no roads with the D-pad: the library is not the one it was written for");
            return;
        }
    g_base = m->base;
    g_tool_finger = (void (*)(char *, const Finger *))(m->base + TOOL_FINGER);
    g_tool_frame = (void (*)(char *))so_hook_keep(m->base + TOOL_FRAME, (void *)tool_frame);
}
