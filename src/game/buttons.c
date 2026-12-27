// See buttons.h. The choice is in settings.txt ("button-tap=cross"). Something new for a button to do needs a line in this list
// and one in do_use() of pad.c.
#include "buttons.h"
#include "../core/settings.h"
#include <math.h>
#include <stdbool.h>
#include <string.h>

static struct { const char *setting, *name; PadButton usual; int places; PadButton button; } g_uses[PAD_USES] = {
    [DO_TAP]      = { "button-tap",      "Tap, OK",               PAD_CROSS,    ANYWHERE },
    [DO_BACK]     = { "button-back",     "Back, close",           PAD_CIRCLE,   ANYWHERE },
    [DO_BUILD]    = { "button-build",    "Build",                 PAD_TRIANGLE, TOWN },
    [DO_MOVE]     = { "button-move",     "Move buildings",        PAD_SQUARE,   TOWN | EDIT },
    [DO_TASKS]    = { "button-tasks",    "Tasks; other buttons",  PAD_SELECT,   TOWN | EDIT },
    [DO_ZOOM_OUT] = { "button-zoom-out", "Zoom out",              PAD_L,        ANYWHERE },
    [DO_ZOOM_IN]  = { "button-zoom-in",  "Zoom in",               PAD_R,        ANYWHERE },
    [DO_TURN]     = { "button-turn",     "Turn the building",     PAD_SQUARE,   HOLDING },
    [DO_STORE]    = { "button-store",    "Put the building away", PAD_TRIANGLE, HOLDING },
};
static const char *const g_names[PAD_BUTTONS] = { "up", "right", "down", "left", "cross", "circle", "square", "triangle", "l", "r", "select", "start" };
static const char *const g_ways[PAD_WAYS] = { "stick-map", "stick-pointer", "d-pad" };
static const char *name_of(PadButton b) { return b == PAD_NONE ? "none" : g_names[b]; }

static void read_choice(void) {
    static bool done;
    if (done) return;
    done = true;
    for (int u = 0; u < PAD_USES; u++) {
        const char *name = settings_get(g_uses[u].setting, "");
        g_uses[u].button = g_uses[u].usual;
        if (!strcmp(name, "none")) g_uses[u].button = PAD_NONE;
        for (int b = PAD_CROSS; b < PAD_START; b++) if (!strcmp(name, g_names[b])) g_uses[u].button = (PadButton)b;
    }
}
const char *pad_use_name(PadUse use) { return g_uses[use].name; }
int pad_use_places(PadUse use) { return g_uses[use].places; }
PadButton pad_button(PadUse use) { read_choice(); return g_uses[use].button; }

static void give(int use, PadButton button) { g_uses[use].button = button; settings_set(g_uses[use].setting, name_of(button)); }
static bool clash(int a, int b) { return a != b && (g_uses[a].places & g_uses[b].places) && g_uses[a].button == g_uses[b].button && g_uses[a].button != PAD_NONE; }
static bool is_free(int use, PadButton b) {
    for (int o = 0; o < PAD_USES; o++) if (o != use && (g_uses[o].places & g_uses[use].places) && g_uses[o].button == b) return false;
    return true;
}
static int how_many(int places) { int n = 0; for (; places; places &= places - 1) n++; return n; }

static PadButton free_one(int use) {
    int k = PAD_CROSS;
    while (k < PAD_START && !is_free(use, (PadButton)k)) k++;
    return k < PAD_START ? (PadButton)k : PAD_NONE;
}
// A free button for it, or else one from another use that can go to a free one itself. Not from `keep`
static void find_place(int use, int keep) {
    PadButton to = free_one(use);
    give(use, to);
    for (int o = 0; o < PAD_USES && to == PAD_NONE; o++) {
        const PadButton his = g_uses[o].button;
        if (o == use || o == keep || his == PAD_NONE) continue;
        give(o, PAD_NONE);
        const bool alone = is_free(use, his);    // (nobody else has it in the same places)
        g_uses[use].button = his;
        const PadButton next = alone ? free_one(o) : PAD_NONE;
        if (next == PAD_NONE) { g_uses[use].button = PAD_NONE; give(o, his); continue; }
        give(o, next);
        give(use, to = his);
    }
}

void pad_choose(PadUse use, PadButton button) {
    read_choice();
    if (use >= PAD_USES || button < PAD_CROSS || button >= PAD_START) return;
    const PadButton old = g_uses[use].button;
    give(use, button);
    if (old != PAD_NONE) for (int o = 0; o < PAD_USES; o++) if (clash(o, use)) give(o, old);         // they change places
    // The old one may now be in the way of a third thing. Of the two, the one that is done in fewer places gets a free button
    for (int a = 0; a < PAD_USES; a++) for (int b = 0; b < a; b++) {
        if (!clash(a, b)) continue;
        const int moves = b == (int)use || (a != (int)use && how_many(g_uses[a].places) <= how_many(g_uses[b].places)) ? a : b;
        find_place(moves, (int)use);
    }
}
void pad_choose_none(PadUse use) {
    read_choice();
    if (use < PAD_USES) give(use, PAD_NONE);
}
void pad_choose_usual(void) {
    read_choice();
    for (int u = 0; u < PAD_USES; u++) give(u, g_uses[u].usual);
    for (int w = 0; w < PAD_WAYS; w++) pad_way_set((PadWay)w, true);
    sticks_usual();
}

static int g_off = -1;                           // a bit for each that is switched off; -1: not read yet
bool pad_way(PadWay way) {
    if (g_off < 0) { g_off = 0; for (int w = 0; w < PAD_WAYS; w++) if (!settings_number(g_ways[w], 1)) g_off |= 1 << w; }
    return !(g_off & 1 << way);
}
void pad_way_set(PadWay way, bool on) {
    if (pad_way(way) == on) return;
    g_off ^= 1 << way;
    settings_set_number(g_ways[way], on);
}
// ---- the sticks -------------------------------------------------------------------------------------------------------------
static const struct { const char *name[2]; int least, step, steps, usual; } g_sticks[STICK_SETTINGS] = {                    // least and step in percent
    [STICK_SPEED] = { { "stick-left-speed-5", "stick-right-speed-5" }, 20, 5, 36, 16 },                                    // (steps of 5 % since 0.5.3)
    [STICK_DEAD]  = { { "stick-left-dead", "stick-right-dead" }, 6, 6, 9, 2 },
};
static int g_step[STICK_SETTINGS][2];
static bool g_swapped, g_sticks_known;
static void read_sticks(void) {
    if (g_sticks_known) return;
    g_sticks_known = true;
    for (int w = 0; w < STICK_SETTINGS; w++) for (int i = 0; i < 2; i++) {
        int usual = g_sticks[w].usual;
        if (w == STICK_SPEED) {                  // up to 0.5.2 it had steps of 20 %, 0 to 9: what was chosen there stays as fast
            const int old = settings_number(i ? "stick-right-speed" : "stick-left-speed", -1);
            if (old >= 0 && old <= 9) usual = old * 4;
        }
        const int k = settings_number(g_sticks[w].name[i], usual);
        g_step[w][i] = k < 0 || k > g_sticks[w].steps ? usual : k;
    }
    g_swapped = settings_number("sticks-swapped", 0) != 0;
}
int stick_steps(StickSetting what) { return g_sticks[what].steps; }
int stick_step(int stick, StickSetting what) { read_sticks(); return g_step[what][stick]; }
int stick_percent(int stick, StickSetting what) { return g_sticks[what].least + g_sticks[what].step * stick_step(stick, what); }
void stick_set(int stick, StickSetting what, int step) {
    if (step < 0 || step > g_sticks[what].steps || step == stick_step(stick, what)) return;
    g_step[what][stick] = step;
    settings_set_number(g_sticks[what].name[stick], step);
}
bool sticks_swapped(void) { read_sticks(); return g_swapped; }
void sticks_swap(bool swapped) {
    if (sticks_swapped() == swapped) return;
    g_swapped = swapped;
    settings_set_number("sticks-swapped", swapped);
}
void sticks_usual(void) {
    for (int w = 0; w < STICK_SETTINGS; w++) for (int i = 0; i < 2; i++) stick_set(i, (StickSetting)w, g_sticks[w].usual);
    sticks_swap(false);
}
int stick_of(PadWay way) { return (way == WAY_POINTER) != sticks_swapped(); }

static float dead(int stick) { return (float)stick_percent(stick, STICK_DEAD) / 100; }
void sticks_read(float *left_x, float *left_y, float *right_x, float *right_y) {
    const float in[2][2] = { { *left_x, *left_y }, { *right_x, *right_y } };
    float *const out[2][2] = { { left_x, left_y }, { right_x, right_y } };
    for (int way = WAY_MAP; way <= WAY_POINTER; way++) for (int k = 0; k < 2; k++) {
        const int stick = stick_of((PadWay)way);
        *out[way][k] = pad_way((PadWay)way) && fabsf(in[stick][k]) >= dead(stick) ? in[stick][k] : 0;
    }
}
float stick_push(PadWay way, float v) {
    const int stick = stick_of(way);
    const float a = fabsf(v), from = dead(stick);
    return a <= from ? 0 : copysignf((a - from) / (1 - from) * (0.35f + 0.65f * a), v) * (float)stick_percent(stick, STICK_SPEED) / 100;
}

bool pad_cross_wanted(void) { return settings_number("dpad-menu", 1) != 0; }
void pad_cross_want(bool cross) { settings_set_number("dpad-menu", cross); }
