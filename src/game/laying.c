// Laying roads, pavements and water with the D-pad.
//
// For these the game has a tool of its own: the piece isn't a building that is held (pad.c moves those). A tap on a square puts the piece there, and in the
// tutorial a finger draws the road from square to square; the tool keeps the squares it goes over. So a press of the D-pad is a tap on the square next to the
// last one. A square where no road can be is left as it is by the game: then the next press in the same direction goes one further, over what is in the way.
#include "laying.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <string.h>

#define TOOL_FRAME 0x5d9498u                     // void (tool): GameState_RoadPlacement looks at the fingers, once a frame. Its squares: from 36 to 40, two ints each
#define CORNER_OF 0x105c528u                     // void (float out[3], const int square[2]): a square of a road is 4 by 4 of the ground's
typedef struct { int x, y; } Square;
static uintptr_t g_base;
static void (*g_tool_frame)(char *tool);
static char *g_tool;
static uint64_t g_seen;
static Square g_at, g_beyond;                    // where the piece was at the last press, and how far beyond it that press went

static void tool_frame(char *tool) {
    g_tool_frame(tool);
    g_tool = tool;
    g_seen = plat_ms();
}
bool laying(void) { return g_tool && plat_ms() - g_seen < 400; }             // (a frame may take that long)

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
bool laying_at(LayingCorner corner[2]) {
    Square s;
    if (!piece(&s)) return false;
    corners(s, corner);
    return true;
}
bool laying_next(int dx, int dy, LayingCorner corner[2]) {
    enum { MOST = 6 };
    Square s;
    if (!piece(&s)) return false;
    const bool same = s.x == g_at.x && s.y == g_at.y && ((g_beyond.x * dx + g_beyond.y * dy) > 0);        // the press before went this way, and nothing came of it
    if (!same || g_beyond.x * dx + g_beyond.y * dy >= MOST) g_beyond = (Square){ 0, 0 };
    g_at = s;
    g_beyond.x += dx;
    g_beyond.y += dy;
    corners((Square){ s.x + g_beyond.x, s.y + g_beyond.y }, corner);
    return true;
}

void laying_apply(const SoModule *m) {
    static const struct { uint32_t at, code[2]; } known[] = { { TOOL_FRAME, { 0xe92d4c70u, 0xe28db010u } }, { CORNER_OF, { 0xed910a00u, 0xeeb13a00u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("pad", "no roads with the D-pad: the library is not the one it was written for");
            return;
        }
    g_base = m->base;
    g_tool_frame = (void (*)(char *))so_hook_keep(m->base + TOOL_FRAME, (void *)tool_frame);
}
