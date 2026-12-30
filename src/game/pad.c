// The game with the Vita's buttons and sticks.
//
// The game knows only fingers. So nearly everything the buttons do is done by a finger of their own (touch_finger): it comes
// down on the button of the game that is picked (spots.c knows where they are), or at the pointer, which starts in the middle.
//
//   in the town        left stick: moves the map; L and R: zoom; D-pad: picks one of the game's buttons; cross: taps
//   in a window        D-pad or left stick: picks a button; cross: taps it; circle: closes the window (Android's Back)
//   the cross          with START > Screen buttons on "D-pad" (hud.c). In the town the D-pad does four things then: up collects (signs.c), held it
//                      collects all on the screen; left friends, right the daily tasks, down the tasks. SELECT picks among the other buttons
//   moving things      D-pad: goes from building to building, cross: picks it up. While L is held (or whatever zooms out) the D-pad does what is on the
//                      cross at the lower left: roads, selecting, the inventory, everything away (hud.c). L alone, pressed for a moment, zooms out
//   selecting          an area is drawn with a finger: the D-pad moves the pointer, and while cross is held it draws
//   with a building    D-pad: moves it by one square; cross: puts it down; square: turns it; circle: leaves it where it was
// The right stick moves the pointer anywhere, for whatever can't be picked.
//
// Which button does what is in buttons.c; the START menu's "Controls" changes it.
#include "pad.h"
#include "game.h"
#include "faraway.h"
#include "hud.h"
#include "options.h"
#include "laying.h"
#include "saves.h"
#include "signs.h"
#include "size.h"
#include "spots.h"
#include "touch.h"
#include "tour.h"
#include "view.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// ---- what the game is at -----------------------------------------------------------------------------------------------------
#define TOWN_VIEW 0x1a45728u                     // its camera is at 112
#define WINDOW_STATE 0x1a459f0u                  // at 8: which window is open, -1: none (libscorpio 0x9cc3a8)
#define WINDOWS 0x1a459f4u                       // all of them by their numbers, from 68 on; at 105 of one: it is open
enum { MOVING_THINGS = 5, SPEECH_LEFT = 8, SPEECH_NO_FACE, SPEECH_LARGE, SPEECH_RIGHT, STORE = 91, SELECTED = 6, TICKET = 49, SELECTING = 98 };  // eMenu_Decoration, eMenu_DialogueLeft, NoAvatar, LargeAvatar and Right; the inventory is the same window as the store
// The buttons at the lower right have no names but numbers: this one and the place in the row. The game's HUDHandler has the places
#define HUD 0x1a53d20u
enum { ROW = 23153, ROW_MOST = 16, BUILD = 293, MOVE = 295 };               // where in it; 255: isn't there
#define TOUCH_LOCK 0x1a4572cu                    // the tutorial's: only one thing may be tapped
#define TOWN_CAN_BE_TOUCHED 0xba9b1cu            // bool (lock, 0, 0)
#define MOVER 0x1a53ce4u                         // moves one building, which is at 44. (At 52: a character that is picked. It can only be put away)
#define MOVE_IT 0x112aa88u                       // void (mover, squares, squares)
// Once the quest "MyPad" is done the game lets several buildings be picked at once: from then on a single one is held by this, too
#define GROUP 0x1a47cb4u                         // its buildings: a tree (first at 12, end at 8, NEXT; a building is at 16 of its node); at 588 and 600 the corners of the box around them
#define GROUP_ANY 0x114bb40u                     // bool (group): does it hold anything?
#define GROUP_ROADS 0x114a04cu                   // bool (group): pieces of road among it?
#define GROUP_MOVE 0x114c118u                    // void (group, squares, squares)
#define NEXT 0x13688a0u                          // node (node)
#define GROUND_AT 0xc83da8u                      // void (vector *out, const float place[2]): what the screen shows there
#define EDIT_BEGINS 0x5f28d0u                    // GameState_Rearrange (state): on
#define EDIT_ENDS 0x5f38d4u                      // and off
#define CAMERA_FRAME 0x111dc50u                  // void (camera, fingers): once a frame
#define SET_ZOOM 0x46217cu                       // void (float)
#define FINGERS 0x1a45a6cu                       // at 60: when the screen was touched last. After 10 seconds the game hides its buttons
#define NOW 0x136d830u                           // int (void): that clock, in ms
typedef struct {
    uint8_t a[32]; float move_x, move_y, fling_x, fling_y;       // 32: how far the map moves in this frame, in pixels
    uint8_t b[16]; float zoom_least, zoom_most;                   // 64
    uint8_t c[56]; float zoom;                                    // 128: more is closer
    uint8_t d[60]; bool on;                                       // 192
} Camera;
_Static_assert(offsetof(Camera, zoom_least) == 64 && offsetof(Camera, zoom) == 128 && offsetof(Camera, on) == 192, "the game's layout");
static uintptr_t g_base;
static int g_w, g_h;
#define OBJECT(global) (*(char **)(g_base + (global)))
#define CALL(type, at) ((type)(g_base + (at)))
static Camera *camera(void) { char *view = OBJECT(TOWN_VIEW); return view ? *(Camera **)(view + 112) : NULL; }

static bool is_open(int window) { const char *all = OBJECT(WINDOWS), *w = all ? *(char **)(all + 68 + 4 * window) : NULL; return w && w[105]; }
static bool someone_talks(void) { for (int i = SPEECH_LEFT; i <= SPEECH_RIGHT; i++) if (is_open(i)) return true; return false; }

static void stay_awake(void) { char *fingers = OBJECT(FINGERS); if (fingers) *(int *)(void *)(fingers + 60) = CALL(int (*)(void), NOW)(); }

static bool group_picked(void) { char *group = OBJECT(GROUP); return group && CALL(int (*)(char *), GROUP_ANY)(group); }
static bool holds_building(void) {
    const char *mover = OBJECT(MOVER);
    return (mover && *(void **)(mover + 44)) || group_picked();
}
// Some things stand on the big squares, those of the roads: 4 by 4
static bool on_big_squares(char *thing) {
    enum { NO_BUILDING = 22 };                   // place in its table of functions: is it something else, a character for example?
    if ((*(int (***)(char *))(void *)thing)[NO_BUILDING](thing)) return false;
    const char *kind = *(char **)(thing + 300);
    return kind && (*(const uint32_t *)(const void *)(kind + 240) & 0x10000);
}
static void move_building(int x, int y) {        // as the game's own scripts do it (0xcbf050)
    char *mover = OBJECT(MOVER), *group = OBJECT(GROUP), *held = mover ? *(char **)(mover + 44) : NULL;
    if (held) {
        const int squares = on_big_squares(held) ? 4 : 1;
        CALL(void (*)(char *, int, int), MOVE_IT)(mover, x * squares, y * squares);
    } else if (group_picked()) {
        bool big = CALL(int (*)(char *), GROUP_ROADS)(group);
        for (char *n = *(char **)(group + 12); n != group + 8 && !big; n = CALL(char *(*)(char *), NEXT)(n)) big = on_big_squares(*(char **)(n + 16));
        CALL(void (*)(char *, int, int), GROUP_MOVE)(group, big ? x * 4 : x, big ? y * 4 : y);
    }
}

static bool only_one_thing(void) {               // the tutorial shows what is to be tapped, and nothing else can be
    char *lock = OBJECT(TOUCH_LOCK);
    return lock && !CALL(int (*)(char *, int, int), TOWN_CAN_BE_TOUCHED)(lock, 0, 0);
}

// The map is moved and zoomed inside the game's own step for its camera, after that has looked at the fingers
static struct { float x, y, closer; } g_map;     // for this frame: pixels, and how many times closer
static void (*g_camera_frame)(Camera *, void *);
static void camera_frame(Camera *c, void *fingers) {
    g_camera_frame(c, fingers);
    if (!c->on || (!g_map.x && !g_map.y && g_map.closer == 1)) return;
    if (only_one_thing()) return;
    if (g_map.x || g_map.y) { c->move_x = -g_map.x; c->move_y = -g_map.y; c->fling_x = c->fling_y = 0; }
    if (g_map.closer == 1) return;
    c->zoom = fminf(fmaxf(c->zoom * g_map.closer, c->zoom_least), c->zoom_most);
    CALL(void SFP (*)(float), SET_ZOOM)(c->zoom);
}

// ---- the game's buttons ----------------------------------------------------------------------------------------------------------
typedef struct { float x, y, w, h; } Area;
static Spot g_spots[300];
static int g_n;
static Area g_around[40];                        // the buttons that are there around the town all the time. Some stay under a window
static int g_around_n;

static Area cut(Area a, Area b) {
    float x = fmaxf(a.x, b.x), y = fmaxf(a.y, b.y), r = fminf(a.x + a.w, b.x + b.w), u = fminf(a.y + a.h, b.y + b.h);
    return (Area){ x, y, fmaxf(r - x, 0), fmaxf(u - y, 0) };
}
static Area all_of(const Spot *s) { return (Area){ (float)s->x, (float)s->y, (float)s->w, (float)s->h }; }
static Area seen_of(const Spot *s) {             // what can be seen of it
    Area a = cut(all_of(s), (Area){ 0, 0, (float)g_w, (float)g_h });
    return s->in_list < 0 ? a : cut(a, all_of(&g_spots[s->in_list]));
}
static bool can_be_seen(const Spot *s) { Area a = seen_of(s); return a.w >= 10 && a.h >= 8 && a.w * a.h * 3 > (float)(s->w * s->h); }
static const Spot *numbered(uint32_t number) {
    for (int i = 0; i < g_n; i++) if (g_spots[i].name == number && !g_spots[i].list) return &g_spots[i];
    return NULL;
}
static const Spot *named(const char *name) { return numbered(spots_number(name)); }
static uint32_t in_row(int what) {               // 0: not there
    const uint8_t *hud = (const uint8_t *)OBJECT(HUD);
    return hud && hud[what] < ROW_MOST ? ROW + (uint32_t)hud[what] : 0;
}
static bool is_around(const Spot *s) {           // (by where it is: the game makes its windows anew every time, often in the same memory)
    const Area a = all_of(s->in_list < 0 ? s : &g_spots[s->in_list]);
    for (int i = 0; i < g_around_n; i++) if (!memcmp(&g_around[i], &a, sizeof a)) return true;
    return false;
}
static void learn_around(void) {
    g_around_n = 0;
    for (int i = 0; i < g_n && g_around_n < 40; i++) if (g_spots[i].in_list < 0) g_around[g_around_n++] = all_of(&g_spots[i]);
}

// ---- the pointer, and what is picked ------------------------------------------------------------------------------------------
static struct {
    bool on;                                     // the buttons are in use: the pointer is there
    bool free;                                   // the right stick has moved it
    bool chosen;                                 // what is picked was picked by the user
    float x, y;
    const void *part;                            // the button that is picked, or NULL
    int spot;                                    // its place in g_spots; -1: not to be found while its list is moved
    Area last;                                   // where it was in the frame before
    PadPlace place;
    uint64_t since, used;                        // when it got to this place; when a button or a stick was used last
} g_pad;
static int g_tap;                                // a tap of our own: so many frames until the finger goes up
static struct { int step, steps, wait, tries; float x, y, dx, dy; Area to; } g_drag;         // a list is being moved; what is picked comes to `to`
static bool g_finger;                            // the finger is down for as long as the button is

static bool can_be_picked(int i) {
    const Spot *s = &g_spots[i];
    if (s->list || s->slider) return false;                              // (the game's sliders are its bars for how far something is)
    if (g_pad.place == WINDOW && (is_around(s) || hud_has(s->name))) return false;
    return can_be_seen(s) || (g_pad.part && s->in_list >= 0 && s->in_list == g_spots[g_pad.spot].in_list);
}
static void pick(int i) {
    g_pad.part = i < 0 ? NULL : g_spots[i].part;
    g_pad.spot = i;
    if (i >= 0) g_pad.last = all_of(&g_spots[i]);
    g_pad.free = g_pad.chosen = false;
    g_drag.tries = 0;
}
static void to_the_middle(void) { pick(-1); g_pad.x = (float)g_w / 2; g_pad.y = (float)g_h / 2; }

// What was picked: where is it now? A list that has been moved may have made its buttons anew: then it is one of the same size
// at the same place.
static int still_there(void) {
    int near = -1;
    float least = 1e9f;
    for (int i = 0; i < g_n; i++) {
        if (g_spots[i].part == g_pad.part) return i;
        const Area a = all_of(&g_spots[i]);
        if (g_spots[i].list || fabsf(a.w - g_pad.last.w) > 2 || fabsf(a.h - g_pad.last.h) > 2) continue;
        const float off = fmaxf(fabsf(a.x - g_pad.last.x), fabsf(a.y - g_pad.last.y));
        if (off < least && off < fminf(a.w, a.h) * 0.6f) { least = off; near = i; }
    }
    return near;
}

// The next button in a direction: near, and as straight ahead as can be
static int next_one(int dx, int dy) {
    const Area from = g_pad.part ? all_of(&g_spots[g_pad.spot]) : (Area){ g_pad.x, g_pad.y, 0, 0 };
    int best = -1;
    float least = 1e9f;
    for (int i = 0; i < g_n; i++) {
        if (g_spots[i].part == g_pad.part || !can_be_picked(i)) continue;
        const bool same_list = g_pad.part && g_spots[i].in_list >= 0 && g_spots[i].in_list == g_spots[g_pad.spot].in_list;
        const Area to = same_list ? all_of(&g_spots[i]) : seen_of(&g_spots[i]);
        const float far_x = to.x + to.w / 2 - from.x - from.w / 2, far_y = to.y + to.h / 2 - from.y - from.h / 2;
        const float ahead = dx ? far_x * (float)dx : far_y * (float)dy;
        const float gap = dx > 0 ? to.x - from.x - from.w : dx < 0 ? from.x - to.x - to.w : dy > 0 ? to.y - from.y - from.h : from.y - to.y - to.h;
        const float beside = dx ? fmaxf(to.y - from.y - from.h, from.y - to.y - to.h) : fmaxf(to.x - from.x - from.w, from.x - to.x - to.w);
        if (ahead < 6 || beside > ahead * 2.5f) continue;
        const float score = fmaxf(gap, 0) + 3 * fmaxf(beside, 0) + 0.3f * fabsf(dx ? far_y : far_x);
        if (score < least) { least = score; best = i; }
    }
    return best;
}

// The button a new window is most likely to be about: a big one, near the middle, the first of a list; not the cross in its corner
static bool g_careful;                           // the window that opens asks whether really all of it is to be put away: "yes" isn't picked by itself
static int main_one(void) {
    const Spot *leave = named("MoveConfirmButton") ? NULL : named("MoveCancelButton");       // (a character: better not put away by accident)
    if (leave) return (int)(leave - g_spots);
    int best = -1;
    float most = -1e9f;
    for (int i = 0; i < g_n; i++) {
        if (!can_be_picked(i)) continue;
        const Area a = seen_of(&g_spots[i]);
        if (g_careful) {                         // "no" is always to the right of "yes"
            if (a.x > most) { most = a.x; best = i; }
            continue;
        }
        const float off_x = a.x + a.w / 2 - (float)g_w / 2, off_y = a.y + a.h / 2 - (float)g_h / 2;
        float score = fminf(a.w * a.h, 6000) / 60 - sqrtf(off_x * off_x + off_y * off_y) / (float)g_w * 80 - a.x / (float)g_w * 20;
        if (g_spots[i].in_list >= 0) {
            const Area list = all_of(&g_spots[g_spots[i].in_list]);
            const float middle = (list.x + list.w / 2) / (float)g_w;
            if (middle > 0.2f && middle < 0.8f) score += 60 - (a.x - list.x) / 5 - (a.y - list.y) / 5;          // (not the row of tasks at the edge)
        } else if (a.w < 50 && a.y < (float)g_h / 4) score -= 60;
        if (a.w < 20 || a.h < 20) score -= 100;                              // (an arrow beside a list)
        if (a.w < 40 && a.h < 40 && g_spots[i].in_list < 0)                  // (the "?" at the upper right: across from the arrow that goes back)
            for (int k = 0; k < g_n; k++) {
                const Area b = seen_of(&g_spots[k]);
                if (g_spots[k].in_list < 0 && !g_spots[k].list && b.w < 50 && b.h < 50 && fabsf(b.y + b.h - a.y - a.h) < 14 && a.x - b.x > 180) { score -= 90; break; }
            }
        if (score > most) { most = score; best = i; }
    }
    return best;
}

// Puts the button that is picked in sight, if it is in a list, with a drag as a finger would do it
static void bring_in_sight(void) {
    const Spot *s = &g_spots[g_pad.spot];
    if (s->in_list < 0 || g_drag.tries >= 4) return;
    const Area list = cut(all_of(&g_spots[s->in_list]), (Area){ 0, 0, (float)g_w, (float)g_h }), a = all_of(s);
    float dx = 0, dy = 0;
    if (a.w <= list.w) {
        const float more = fminf(a.w / 3, (list.w - a.w) / 2);           // and a bit of what comes after it
        if (a.x < list.x - 2) dx = list.x - a.x + more;
        else if (a.x + a.w > list.x + list.w + 2) dx = list.x + list.w - a.x - a.w - more;
    }
    if (a.h <= list.h) {
        const float more = fminf(a.h / 3, (list.h - a.h) / 2);
        if (a.y < list.y - 2) dy = list.y - a.y + more;
        else if (a.y + a.h > list.y + list.h + 2) dy = list.y + list.h - a.y - a.h - more;
    }
    if (!dx && !dy) return;
    if (dx && fabsf(dx) < 24) dx = copysignf(24, dx);                    // (less than 20 pixels is no drag: game.c)
    if (dy && fabsf(dy) < 24) dy = copysignf(24, dy);
    dx = fminf(fmaxf(dx, -list.w * 0.9f), list.w * 0.9f);
    dy = fminf(fmaxf(dy, -list.h * 0.9f), list.h * 0.9f);
    g_drag.to = (Area){ a.x + dx, a.y + dy, a.w, a.h };
    g_drag.x = list.x + list.w / 2 - dx / 2;
    g_drag.y = list.y + list.h / 2 - dy / 2;
    g_drag.dx = dx;
    g_drag.dy = dy;
    g_drag.step = 0;
    g_drag.steps = 5 + (int)(fmaxf(fabsf(dx), fabsf(dy)) / 40);
    g_drag.tries++;
}
static bool dragging(void) {                     // true: nothing else can be done yet
    if (g_drag.steps) {
        const float t = fminf((float)g_drag.step / (float)g_drag.steps, 1), eased = t * (2 - t);
        if (g_drag.step++ <= g_drag.steps + 2) touch_finger(true, (int)(g_drag.x + g_drag.dx * eased), (int)(g_drag.y + g_drag.dy * eased));
        else { touch_finger(false, 0, 0); g_drag.steps = 0; g_drag.wait = 3; }     // (it stood still first: the list stays where it is)
        return true;
    }
    return g_drag.wait > 0 && g_drag.wait--;
}

// ---- the frame -----------------------------------------------------------------------------------------------------------------------
static struct { uint32_t button; uint64_t until; } g_wanted;                 // a button of the game to be tapped as soon as it is there
static void tap_button(uint32_t number) { g_wanted.button = number; g_wanted.until = number ? plat_ms() + 900 : 0; }
static void tap_named(const char *name) { tap_button(spots_number(name)); }
static bool g_had_cross;                         // the cross was there, and the game has only hidden its buttons since
static bool g_follow;                            // the map goes along with the building that is held
static void tap_of_held(const char *name) { tap_named(name); g_wanted.until = plat_ms() + 2000; g_follow = true; }               // its buttons are where it is
static bool tap_wanted(void) {
    if (!g_wanted.until) return false;
    if (plat_ms() > g_wanted.until) { g_wanted.until = 0; return false; }
    const Spot *s = numbered(g_wanted.button);
    if (!s || !can_be_seen(s)) return false;
    const Area a = seen_of(s);
    touch_finger(true, (int)(a.x + a.w / 2), (int)(a.y + a.h / 2));
    g_tap = 4;
    g_wanted.until = 0;
    return true;
}
// Not every window is one for the game too. But its bars of buttons are at the edges of the screen, and a window is in the middle.
static bool something_in_the_middle(void) {
    for (int i = 0; i < g_n; i++) {
        if (hud_has(g_spots[i].name)) continue;  // (the cross reaches further in)
        const Area a = seen_of(&g_spots[i]);
        const float x = (a.x + a.w / 2) / (float)g_w, y = (a.y + a.h / 2) / (float)g_h;
        if (!g_spots[i].list && !g_spots[i].slider && can_be_seen(&g_spots[i]) && x > 0.17f && x < 0.83f && y > 0.12f && y < 0.82f) return true;
    }
    return false;
}
// The edit mode while an area is to be selected: there is nothing but one button then, which has no name and leaves it
static bool selecting(void) { return is_open(SELECTING) && !holds_building(); }
static const Spot *way_out_of_selecting(void) {
    for (int i = 0; i < g_n; i++) if (g_spots[i].in_list < 0 && !g_spots[i].list && !g_spots[i].slider && can_be_seen(&g_spots[i]) && g_spots[i].x < g_w / 4 && g_spots[i].y < g_h / 4) return &g_spots[i];
    return NULL;
}
// The game's edit mode can lose all its buttons: when it believes that a finger is held on the ground it waits for an area to be drawn, and hides everything until that finger goes up.
// If there is no such finger (touch.c), nothing helps then, Android's Back button neither. So when there is no button at all for a while, it forgets its fingers, and gets one
// that does come and go: with that the area counts as drawn, and there are the buttons for what is in it
static bool g_edit;                              // the game's state for it is on
static void (*g_edit_begins)(void *state), (*g_edit_ends)(void *state);
static void edit_begins(void *state) { g_edit = true; g_edit_begins(state); }
static void edit_ends(void *state) { g_edit = false; g_edit_ends(state); }
static void find_the_way_out(uint64_t ms) {
    static uint64_t since;
    static bool down;
    if (down) { touch_finger(false, 0, 0); down = false; since = 0; return; }
    bool some = !g_edit || g_pad.place != EDIT || holds_building() || is_open(SELECTING) || is_open(SELECTED) || g_finger;
    for (int i = 0; i < g_n && !some; i++) some = !g_spots[i].slider && can_be_seen(&g_spots[i]);
    if (some || !since) { since = some ? 0 : ms; return; }
    if (ms - since < 3000) return;
    LOGW("pad", "the edit mode had no buttons any more: it waited for a finger that isn't there");
    game_forget_fingers();
    touch_finger(true, g_w / 2, g_h / 2);
    down = true;
}
static PadPlace where(void) {
    if (someone_talks()) return TOWN;            // (in the tutorial also with a building held, or over a window: a tap anywhere goes on)
    const Camera *c = camera();
    const char *window = OBJECT(WINDOW_STATE);
    if ((window && *(const int *)(window + 8) != -1) || !c || !c->on) return WINDOW;
    if (holds_building() || laying()) return HOLDING;
    if (something_in_the_middle()) return WINDOW;
    return is_open(MOVING_THINGS) ? EDIT : TOWN;
}

// The directions repeat while they are held
static bool direction(const PadState *now, bool with_stick, uint64_t ms, int *dx, int *dy) {
    static int held = -1;
    static uint64_t next, since;
    int d = -1;
    for (int b = PAD_UP; b <= PAD_LEFT; b++) if (now->held & 1u << b) d = b;
    if (d < 0 && with_stick) {
        if (fabsf(now->left_x) > 0.55f && fabsf(now->left_x) >= fabsf(now->left_y)) d = now->left_x > 0 ? PAD_RIGHT : PAD_LEFT;
        else if (fabsf(now->left_y) > 0.55f) d = now->left_y > 0 ? PAD_DOWN : PAD_UP;
    }
    const bool fresh = d != held;
    held = d;
    if (d < 0 || (!fresh && ms < next)) return false;
    if (fresh) since = ms;
    next = ms + (fresh ? 380 : ms - since < 1500 ? 120 : 60);
    *dx = d == PAD_RIGHT ? 1 : d == PAD_LEFT ? -1 : 0;
    *dy = d == PAD_DOWN ? 1 : d == PAD_UP ? -1 : 0;
    return true;
}

// ---- the town below: from building to building, from sign to sign ------------------------------------------------------------------
typedef struct { float x, up, y; } Ground;       // the game's: up is up
typedef struct { float x, y, ax, ay, bx, by, all; } Lie;                     // how the map lies on the screen
static bool lie_of_map(Lie *l) {
    const float at[3][2] = { { 0, 0 }, { 100, 0 }, { 0, 100 } };             // what is there says it
    Ground o[3];
    for (int i = 0; i < 3; i++) CALL(void (*)(Ground *, const float *), GROUND_AT)(&o[i], at[i]);
    *l = (Lie){ o[0].x, o[0].y, o[1].x - o[0].x, o[1].y - o[0].y, o[2].x - o[0].x, o[2].y - o[0].y, 0 };
    l->all = l->ax * l->by - l->ay * l->bx;
    return fabsf(l->all) >= 1e-6f;
}
static void on_screen(const Lie *l, const Ground *g, float *x, float *y) {
    const float gx = g->x - l->x, gy = g->y - l->y;
    *x = (gx * l->by - gy * l->bx) / l->all * 100;
    *y = (gy * l->ax - gx * l->ay) / l->all * 100;
}
// Moves the map until that place on the screen is well inside it
static void bring_near(float x, float y, float seconds) {
    const float left = (float)g_w * 0.3f, right = (float)g_w * 0.75f, top = (float)g_h * 0.2f, low = (float)g_h * 0.6f;
    const float dx = x < left ? x - left : x > right ? x - right : 0, dy = y < top ? y - top : y > low ? y - low : 0;
    g_map.x = dx * fminf(seconds * 7, 1);
    g_map.y = dy * fminf(seconds * 7, 1);
}

static struct { bool on; Ground at; } g_jump;    // the pointer stays on this place, wherever the map goes
static bool jump(int dx, int dy) {               // to the next building in that direction; false: none is known
    Lie l;
    Ground g = { 0 }, best = { 0 };
    float least = 1e9f, x, y;
    int n = 0;
    if (!lie_of_map(&l)) return false;
    for (; faraway_building(n, &g.x, &g.y); n++) {
        on_screen(&l, &g, &x, &y);
        const float far_x = x - g_pad.x, far_y = y - g_pad.y, ahead = dx ? far_x * (float)dx : far_y * (float)dy, beside = fabsf(dx ? far_y : far_x);
        if (ahead < 8 || beside > ahead * 1.5f) continue;
        const float score = ahead + 2 * beside;
        if (score < least) { least = score; best = g; }
    }
    if (least < 1e9f) { g_jump.on = true; g_jump.at = best; }
    return n > 0;
}
static void keep_jump(float seconds) {
    Lie l;
    float x, y;
    if (!g_jump.on || !lie_of_map(&l)) return;
    on_screen(&l, &g_jump.at, &x, &y);
    bring_near(x, y, seconds);
    g_pad.x = fminf(fmaxf(x, 8), (float)g_w - 8);
    g_pad.y = fminf(fmaxf(y, 8), (float)g_h - 8);
    g_pad.free = true;
}

enum { HELD_MS = 450 };
static struct {
    const void *part;                            // the sign the pointer is on
    Area at;
    bool all;                                    // one after the other, all that can be seen
    int wait;
    const void *been[128];                       // these had their turn
    int n;
} g_collect;
static bool has_been(const void *part) { for (int i = 0; i < g_collect.n; i++) if (g_collect.been[i] == part) return true; return false; }
static void was_there(const void *part) { if (g_collect.n == 128) g_collect.n = 0; g_collect.been[g_collect.n++] = part; }
static bool under_a_button(float x, float y) {
    for (int i = 0; i < g_n; i++) if (x >= (float)g_spots[i].x - 2 && y >= (float)g_spots[i].y - 2 && x <= (float)(g_spots[i].x + g_spots[i].w) + 2 && y <= (float)(g_spots[i].y + g_spots[i].h) + 2) return true;
    if (!pad_cross_wanted()) return false;
    const HudBox b = hud_box(CELL_UP);
    return x >= (float)b.x && y >= (float)b.y && x <= (float)(b.x + b.w) && y <= (float)(b.y + b.h);
}
static bool in_reach(const Area *a) {            // can a finger tap it as things are?
    const float x = a->x + a->w / 2, y = a->y + a->h / 2;
    return x > 8 && y > 8 && x < (float)g_w - 8 && y < (float)g_h - 8 && !under_a_button(x, y);
}
// The next one: near the pointer, and rather one that can be seen, of those that haven't had their turn
typedef struct { bool seen_only; float least; Spot best; } Search;
static void look_at(const Spot *sign, void *user) {
    Search *s = user;
    const Area a = all_of(sign);
    const bool seen = in_reach(&a);
    if ((s->seen_only && !seen) || has_been(sign->part)) return;
    const float dx = a.x + a.w / 2 - g_pad.x, dy = a.y + a.h / 2 - g_pad.y, score = sqrtf(dx * dx + dy * dy) + (seen ? 0 : (float)g_w);
    if (score < s->least) { s->least = score; s->best = *sign; }
}
static Spot next_sign(bool seen_only) {          // part NULL: there is none
    Search s = { seen_only, 1e9f, { 0 } };
    signs_each(seen_only, look_at, &s);
    return s.best;
}
static void collect_none(void) { g_collect.part = NULL; g_collect.all = false; }
static void collect_next(void) {
    Spot s = next_sign(false);
    if (!s.part && g_collect.n) { g_collect.n = 0; s = next_sign(false); }   // (once round: again from the first)
    if (!s.part) { collect_none(); return; }
    pick(-1);
    g_collect.part = s.part;
    was_there(s.part);
}
static void collect_all(void) {                  // a tap on each. What a tap opens (a window, someone who talks) ends it: the place is another one then
    if (g_collect.wait && g_collect.wait--) return;
    const Spot s = next_sign(true);
    if (!s.part) { collect_none(); return; }
    const Area a = all_of(&s);
    was_there(s.part);
    g_pad.x = a.x + a.w / 2;
    g_pad.y = a.y + a.h / 2;
    touch_finger(true, (int)g_pad.x, (int)g_pad.y);
    g_tap = 2;
    g_collect.wait = 1;
}
static void keep_collect(float seconds) {
    Spot s;
    if (!g_collect.part) return;
    if (!signs_where(g_collect.part, &s)) { collect_none(); return; }        // taken
    const Area a = g_collect.at = all_of(&s);
    bring_near(a.x + a.w / 2, a.y + a.h / 2, seconds);
    g_pad.x = fminf(fmaxf(a.x + a.w / 2, 8), (float)g_w - 8);
    g_pad.y = fminf(fmaxf(a.y + a.h / 2, 8), (float)g_h - 8);
    g_pad.free = true;
}

static bool g_cross;                             // it is on the screen
static struct { bool held, used; uint64_t since, zoom_until; } g_menu;       // the edit mode's: L is held for the D-pad; it was used
static bool g_others;                            // SELECT: the D-pad goes among the game's other buttons for now
static bool g_tile;                              // a finger is on "collect"
static bool g_tile_before;
static bool before_tile(void) { const bool was = g_tile_before; g_tile_before = true; return was; }

static uint64_t g_into_list;                     // when a list was asked for: once it is there, the first in it is picked
static int first_in_list(void) {
    for (int i = 0; i < g_n; i++) if (g_spots[i].in_list >= 0 && can_be_picked(i)) return i;
    return -1;
}

// The edit mode's row of roads, pavements and water, at the left: Square puts the D-pad in it, Circle takes it out again. One of them taken, the row is still there afterwards, at the same one
static struct { bool on; int at; uint64_t until; } g_pieces;                 // until: it is still to come, if the row wasn't open
static int row_of_pieces(int nth) {              // the nth in it, from 0 on; the last one, if there are fewer. -1: there is no row
    int n = 0, last = -1;
    for (int i = 0; i < g_n; i++) {
        const int list = g_spots[i].in_list;
        if (list < 0 || g_spots[list].x + g_spots[list].w > g_w / 4 || (last >= 0 && g_spots[i].y == g_spots[last].y)) continue;         // (some have two buttons, one over the other)
        last = i;
        if (n++ == nth) return i;
    }
    return last;
}
static void pick_piece(int nth) {
    const int i = row_of_pieces(nth);
    if (i < 0) return;
    g_pieces.at = nth;
    pick(i);
    g_pad.chosen = true;
    bring_in_sight();
}
static void next_piece(int by) {
    const int to = g_pieces.at + by;
    if (to >= 0 && row_of_pieces(to) != row_of_pieces(to - 1)) pick_piece(to);
}
static bool inside_a_piece(void) { const int i = row_of_pieces(0); return i >= 0 && g_spots[i].name != spots_number("TileSelectButton"); }             // (the monorail has a row of its own)
static void to_the_pieces(void) {
    g_others = g_jump.on = false;
    g_pieces.on = true;
    if (row_of_pieces(0) < 0) { tap_named("TileSideBarButton"); g_pieces.until = plat_ms() + 1500; }
    else pick_piece(g_pieces.at);
}
static void out_of_the_pieces(void) { g_pieces.on = false; to_the_middle(); }

static void go(int dx, int dy) {                 // the D-pad
    if (g_pad.place == HOLDING) {
        // The town is seen from a corner: right is one square to the upper right, and so on round
        move_building(dx, dy);
        g_pad.free = false;
        g_follow = true;
        return;
    }
    if (g_pieces.on) { if (dy) next_piece(dy); return; }
    if (g_pad.place == EDIT && pad_cross_wanted() && !g_others && jump(dx, dy)) return;
    const int to = next_one(dx, dy);
    if (to < 0) return;
    pick(to);
    g_pad.chosen = true;
    bring_in_sight();
}

// ---- the scratch ticket: what is under it comes out where the finger goes. Cross held scratches all of it by itself; with a stick or the D-pad one scratches where one wants
static bool can_scratch(void) {
    if (!is_open(TICKET) || g_pad.place != WINDOW) return false;
    for (int i = 0; i < g_n; i++) if (can_be_picked(i) && seen_of(&g_spots[i]).y > (float)g_h * 0.6f) return false;       // (it is done: a button came)
    return true;
}
static float g_scratched;                        // how far it is: rows, from the top to the bottom and again
static void scratch(float seconds) {
    enum { ROWS = 9 };
    static const Area of = { 0.265f, 0.17f, 0.465f, 0.36f };                 // its fields, as parts of the screen (size.c has made it twice as big)
    g_scratched += seconds * 5;
    if (g_scratched >= ROWS) g_scratched -= ROWS;
    const int row = (int)g_scratched;
    const float along = g_scratched - (float)row;
    g_pad.x = (of.x + of.w * (row & 1 ? 1 - along : along)) * (float)g_w;
    g_pad.y = (of.y + of.h * ((float)row + 0.5f) / ROWS) * (float)g_h;
    g_pad.free = true;
    g_pad.part = NULL;
    g_pad.spot = -1;
}

// The camera of the mode for moving buildings: Triangle, which has nothing else to do there, unless the player gave it something (START > Controls)
static PadButton photo_button(void) {
    for (int u = 0; u < PAD_USES; u++) if ((pad_use_places((PadUse)u) & EDIT) && pad_button((PadUse)u) == PAD_TRIANGLE) return PAD_NONE;
    return PAD_TRIANGLE;
}
static void do_use(PadUse u) {
    switch (u) {
    case DO_TAP:
        if (g_pad.place == HOLDING && !g_pad.free) { if (laying()) laying_put_down(); tap_of_held("MoveConfirmButton"); break; }
        if (g_pad.part) { const Area a = seen_of(&g_spots[g_pad.spot]); g_pad.x = a.x + a.w / 2; g_pad.y = a.y + a.h / 2; }
        touch_finger(true, (int)g_pad.x, (int)g_pad.y);
        g_finger = true;
        break;
    case DO_BACK:
        if (g_pad.place == EDIT && selecting() && way_out_of_selecting()) { tap_button(way_out_of_selecting()->name); break; }
        if (g_pieces.on) { if (inside_a_piece()) { tap_named("TileSideBarButton"); g_pieces.at = 0; g_pieces.until = plat_ms() + 1500; } else out_of_the_pieces(); break; }
        // In the town itself the game would ask whether to leave it
        if (g_others) { g_others = false; to_the_middle(); break; }
        if (g_collect.part) { collect_none(); to_the_middle(); break; }
        if (g_pad.place == TOWN && g_cross && hud_tasks_open()) { tap_named("TasksButton"); to_the_middle(); break; }
        if (g_pad.place == HOLDING) tap_of_held("MoveCancelButton");
        else if (g_pad.place == EDIT) tap_named("DecorExitButton");
        else if (g_pad.place == WINDOW) game_back();
        else to_the_middle();
        break;
    case DO_BUILD: tap_button(in_row(BUILD)); break;
    case DO_MOVE:
        if (g_pad.place == EDIT && selecting()) do_use(DO_BACK);
        else if (g_pad.place == EDIT && g_pieces.on) out_of_the_pieces();
        else if (g_pad.place == EDIT && pad_way(WAY_PICK) && named("TileSideBarButton")) to_the_pieces();
        else if (g_pad.place == EDIT) tap_named("DecorExitButton");
        else if (numbered(in_row(BUILD)) || g_had_cross) tap_button(in_row(MOVE));          // (in a friend's town there are only two, and the second goes home)
        break;
    case DO_TASKS:                                  // opens and closes the row of tasks: the first one is picked when it opens
        if ((g_cross && !hud_tasks_open()) || g_pad.place == EDIT) {                             // (the tasks are on the D-pad)
            g_others = !g_others;
            g_pieces.on = g_jump.on = false;
            collect_none();
            if (g_others) { const int i = next_one(0, 1), k = i >= 0 ? i : next_one(1, 0); if (k >= 0) { pick(k); g_pad.chosen = true; } }
            else to_the_middle();
            break;
        }
        tap_named("TasksButton");
        g_into_list = first_in_list() < 0 ? plat_ms() : 0;
        break;
    case DO_TURN: tap_of_held("MoveFlipButton"); break;
    case DO_STORE: g_careful = group_picked(); tap_of_held("MoveInventoryButton"); break;                      // (for several the game asks first)
    default: break;                              // (zooming goes on while the button is held: below)
    }
}

// A list goes on by what can be seen of it
static void turn_page(int way) {
    int list = g_pad.part ? g_spots[g_pad.spot].in_list : -1;
    for (int i = 0; i < g_n && list < 0; i++) if (can_be_picked(i)) list = g_spots[i].in_list;
    if (list < 0) return;
    const Area seen = cut(all_of(&g_spots[list]), (Area){ 0, 0, (float)g_w, (float)g_h });
    float low = seen.y + seen.h, right = seen.x + seen.w;
    bool upright = false;
    for (int i = 0; i < g_n; i++) if (g_spots[i].in_list == list) {
        const Area a = all_of(&g_spots[i]);
        if (a.x + a.w > right + 2 || a.x < seen.x - 2) { upright = false; break; }
        if (a.y + a.h > low + 2 || a.y < seen.y - 2) upright = true;
    }
    g_drag.dx = upright ? 0 : -(float)way * seen.w * 0.8f;
    g_drag.dy = upright ? -(float)way * seen.h * 0.8f : 0;
    g_drag.x = seen.x + seen.w / 2 - g_drag.dx / 2;
    g_drag.y = seen.y + seen.h / 2 - g_drag.dy / 2;
    g_drag.step = 0;
    g_drag.steps = 12;
    g_pad.part = NULL;                           // the first one that can be seen is picked then
    g_pad.chosen = false;
}

// The building stays in sight while it is moved. The game's bar of buttons is right below it; that of a group is always in the same place
static void follow(float seconds) {
    const Spot *s = named("MoveConfirmButton");
    LayingCorner c[2];
    float x = 0, y = 0;
    if (laying()) { if (!laying_at(c) || !view_where((c[0].x + c[1].x) / 2, (c[0].y + c[1].y) / 2, &x, &y)) return; }
    else if (!s) return;
    else { const Area bar = all_of(s); x = bar.x + bar.w * 2.5f; y = bar.y; }
    if (group_picked()) {
        const Ground *box = (const Ground *)(void *)(OBJECT(GROUP) + 588);
        Lie l;
        if (!lie_of_map(&l)) return;
        on_screen(&l, &(Ground){ (box[0].x + box[1].x) / 2, 0, (box[0].y + box[1].y) / 2 }, &x, &y);
    }
    const float left = (float)g_w * 0.25f, top = (float)g_h * 0.35f, w = (float)g_w * 0.5f, h = (float)g_h * 0.45f;
    const float dx = x < left ? x - left : x > left + w ? x - left - w : 0, dy = y < top ? y - top : y > top + h ? y - top - h : 0;
    if (!dx && !dy) { g_follow = false; return; }
    g_map.x = dx * fminf(seconds * 6, 1);
    g_map.y = dy * fminf(seconds * 6, 1);
}

// The D-pad with the cross on the screen. A press while the game has hidden its buttons brings them back, and counts as soon as they are there
static void use_cross(unsigned pressed, unsigned held, uint64_t ms) {
    static uint64_t since;
    static unsigned late;
    static uint64_t until;
    enum { ALL = 1 << PAD_UP | 1 << PAD_RIGHT | 1 << PAD_DOWN | 1 << PAD_LEFT };
    if (pressed & 1u << PAD_UP) { collect_next(); since = ms; }
    if (!(held & 1u << PAD_UP)) { since = 0; g_collect.all = false; }
    else if (since && ms - since > HELD_MS) { since = 0; collect_none(); g_collect.n = 0; g_collect.all = true; }
    if (pressed & ALL & ~(1u << PAD_UP)) { late = pressed; until = ms + 800; }
    if (ms > until) return;
    if (!g_cross) return;
    until = 0;
    collect_none();
    for (int b = PAD_RIGHT; b <= PAD_LEFT; b++) {
        const uint32_t button = late & 1u << b ? hud_button((Cell)b) : 0;
        if (!button) continue;
        tap_button(button);
        if (b == PAD_DOWN) g_into_list = first_in_list() < 0 ? plat_ms() : 0;
        break;
    }
}

// The game opens the row of tasks when a town opens. It lies over the place of the cross: so it is closed once, as soon as nothing else is going on
static bool close_tasks(bool used, uint64_t ms) {                            // true: a finger of ours is down
    static bool done;
    static uint64_t since, open_since;
    static int down;
    if (down) { if (!--down) touch_finger(false, 0, 0); return true; }
    if (done || !g_cross) return false;
    if (!since) since = ms;
    if (used || ms - since > 20000) { done = true; return false; }           // (whoever is playing already decides for himself)
    if (!hud_tasks_open()) { open_since = 0; return false; }
    if (!open_since) open_since = ms;
    const Spot *s = named("TasksButton");
    if (ms - open_since < 1200 || !s) return false;
    done = true;
    touch_finger(true, s->x + s->w / 2, s->y + s->h / 2);
    down = 4;
    return true;
}

// The edit mode, while its cross is there. true: the D-pad is for that now
static bool use_edit_cross(unsigned pressed, unsigned held, uint64_t ms) {
    enum { SHORT_MS = 300, ZOOM_MS = 260 };
    const unsigned key = pad_button(DO_ZOOM_OUT) == PAD_NONE ? 0 : 1u << pad_button(DO_ZOOM_OUT);
    if (pressed & key) { g_menu.held = true; g_menu.used = false; g_menu.since = ms; }
    if (!g_menu.held) return false;
    if (!(held & key)) {
        if (!g_menu.used && ms - g_menu.since < SHORT_MS) g_menu.zoom_until = ms + ZOOM_MS;
        g_menu.held = false;
        return false;
    }
    for (int b = PAD_UP; b <= PAD_LEFT; b++) {
        if (!(pressed & 1u << b) || !hud_button((Cell)b)) continue;
        g_menu.used = true;
        g_jump.on = false;
        tap_button(hud_button((Cell)b));
        g_careful = b == PAD_DOWN;
        break;
    }
    return true;
}

// The speed test moves the map (tour.c)
static bool fly(float seconds) {
    TourStep s;
    const Camera *c = camera();
    Lie l;
    if (!c || !tour_frame(g_w, &s)) return false;
    g_map.x = g_map.y = 0;
    if (s.to_place && lie_of_map(&l)) {
        float x, y;
        on_screen(&l, &(Ground){ s.place_x, 0, s.place_z }, &x, &y);
        const float dx = x - (float)g_w / 2, dy = y - (float)g_h / 2, far = hypotf(dx, dy);
        const float part = s.most > 0 ? fminf(s.most / fmaxf(far, 1), 1) : fminf(seconds * 4, 1);
        g_map.x = dx * part;
        g_map.y = dy * part;
        if (s.most > 0 && far < (float)g_w / 20) tour_arrived();
    }
    const float wanted = s.far ? c->zoom_least : fminf(fmaxf(0.75f, c->zoom_least), c->zoom_most);             // 0.75: as a town opens
    g_map.closer = powf(wanted / c->zoom, fminf(seconds * 4, 1));
    if (fabsf(g_map.closer - 1) < 0.001f) g_map.closer = 1;
    return true;
}
static bool uses(PadUse u, unsigned buttons) { return (pad_use_places(u) & (int)g_pad.place) && (buttons & 1u << pad_button(u)); }

void pad_frame(const PadState *all) {
    PadState some = *all;                        // without what is switched off (START > Controls)
    const PadState *now = &some;
    sticks_read(&some.left_x, &some.left_y, &some.right_x, &some.right_y);   // (from here on "left" is what moves the map)
    if (!pad_way(WAY_PICK)) some.held &= ~(1u << PAD_UP | 1u << PAD_RIGHT | 1u << PAD_DOWN | 1u << PAD_LEFT);
    static unsigned before;
    static uint64_t last_us, learned;
    static bool spoiled;                         // SELECT, with START: that closes the app
    const uint64_t us = plat_us(), ms = us / 1000;
    const float seconds = fminf((float)(us - last_us) / 1e6f, 0.1f);
    unsigned pressed = now->held & ~before, released = before & ~now->held;
    last_us = us;
    before = now->held;
    g_map.x = g_map.y = 0;
    g_map.closer = 1;
    if (!g_base || game_stage() != GAME_IN_TOWN) return;
    if (g_tile) { if (!(before_tile())) pressed |= 1u << PAD_UP; some.held |= 1u << PAD_UP; }
    static bool in_town;                         // (as it was a frame ago)
    options_frame();
    const bool arranged = hud_frame();           // (also under a window: nothing jumps when one opens)
    g_cross = arranged && in_town;

    // SELECT counts when it is let go
    const unsigned select = 1u << PAD_SELECT;
    if (pressed & select) spoiled = false;
    if (now->held & 1u << PAD_START) spoiled = true;
    const bool at_release = (released & select) && !spoiled;
    pressed = (pressed & ~select) | (at_release ? select : 0);

    const float lx = stick_push(WAY_MAP, now->left_x), ly = stick_push(WAY_MAP, now->left_y);
    float rx = stick_push(WAY_POINTER, now->right_x), ry = stick_push(WAY_POINTER, now->right_y);
    const bool used = (now->held & ~(1u << PAD_START | select)) || at_release || lx || ly || rx || ry;
    laying_new_frame();
    if (tour_on()) {                             // (only what the line on the screen says ends it: a stick that was touched did, and nobody knew why it stood still)
        if (pressed & (1u << PAD_CIRCLE | 1u << PAD_START)) tour_stop("a button was pressed");
        else if (where() != TOWN) tour_stop("a window of the game opened");
        else if (fly(seconds)) saves_busy();
        return;
    }
    if (used) saves_busy();
    if (!g_pad.on && !used && !pad_cross_wanted() && ms - learned < 500) return;

    g_n = spots_find(g_spots, (int)(sizeof g_spots / sizeof *g_spots));
    const PadPlace place = where();
    in_town = place == TOWN && !someone_talks();
    if (place != g_pad.place) {
        if (place != WINDOW) g_careful = false;
        g_pad.place = place;
        g_pad.since = ms;
        g_wanted.until = 0;
        g_others = g_jump.on = false;
        collect_none();
        g_follow = place == HOLDING;             // (something bought may be anywhere in the town)
        to_the_middle();
        if (place == TOWN) g_pieces.on = false;
        if (place == EDIT && g_pieces.on) g_pieces.until = ms + 1500;
    }
    if (place != WINDOW && ms - g_pad.since > 1500 && ms - learned >= 500) { learn_around(); learned = ms; }
    find_the_way_out(ms);
    if (close_tasks(used, ms)) return;
    if (!used && !g_pad.on) return;
    const bool appears = !g_pad.on;
    if (appears) { g_pad.on = true; to_the_middle(); }
    if (used) { g_pad.used = ms; stay_awake(); }

    if (g_pad.part) {
        const int i = still_there();
        if (i >= 0) { g_pad.part = g_spots[i].part; g_pad.spot = i; g_pad.last = all_of(&g_spots[i]); }
        else if (g_drag.steps || g_drag.wait) { g_pad.spot = -1; g_pad.last = g_drag.to; }
        else to_the_middle();
    }

    // What goes on by itself
    static bool late;                            // cross, while a tap was still going on
    if (place == HOLDING && laying()) {
        int dx, dy;
        if (direction(now, false, ms, &dx, &dy)) { laying_go(dx, dy); g_pad.free = false; g_follow = true; }
        late |= g_tap && uses(DO_TAP, pressed);
    } else late = false;
    if (g_tap) { if (!--g_tap) touch_finger(false, 0, 0); return; }
    if (tap_wanted()) return;
    if (dragging()) return;
    if ((place == WINDOW || (place == TOWN && only_one_thing() && !someone_talks())) && !g_pad.chosen && !g_pad.free && !g_finger) {
        const int i = can_scratch() ? -1 : main_one();
        if (i >= 0) pick(i); else to_the_middle();
    }
    if (g_pad.part && g_pad.chosen && !g_finger) bring_in_sight();
    if (g_pieces.on && g_pieces.until && place == EDIT) {
        if (ms > g_pieces.until) g_pieces.until = 0;
        if (row_of_pieces(0) >= 0 && !(inside_a_piece() && g_pieces.at == 0 && g_pieces.until)) { g_pieces.until = 0; pick_piece(g_pieces.at); }
    }
    if (g_into_list) {
        const int i = ms - g_into_list > 170 && place == TOWN ? first_in_list() : -1;
        if (ms - g_into_list > 1200) g_into_list = 0;
        if (i >= 0) { pick(i); g_pad.chosen = true; g_into_list = 0; }
    }

    // The sticks
    if (place != WINDOW && (lx || ly)) {
        const float speed = (float)g_w * 0.9f * seconds;
        g_map.x = lx * speed;
        g_map.y = ly * speed;
        g_follow = false;
        if (g_pad.part || g_jump.on || g_collect.part) to_the_middle();
        g_jump.on = false;
        collect_none();
    } else if (g_follow) follow(seconds);
    else if (g_collect.part) keep_collect(seconds);
    else keep_jump(seconds);
    static bool scratched;
    const bool scratches = can_scratch();
    if (scratched && !scratches && !g_finger) { to_the_middle(); g_scratched = 0; }              // (all that is left is OK: that is picked)
    if (scratches || !g_finger) scratched = scratches;
    const bool selects = scratches || (place == EDIT && selecting());
    if (scratches && !rx && !ry) { rx = lx; ry = ly; }                       // (nothing else for the left stick to do there)
    if (selects) {                               // (an area is drawn slowly, so the D-pad has two thirds of the stick's speed)
        const int held = (int)now->held;
        rx += 0.65f * (float)((held >> PAD_RIGHT & 1) - (held >> PAD_LEFT & 1));
        ry += 0.65f * (float)((held >> PAD_DOWN & 1) - (held >> PAD_UP & 1));
    }
    static bool by_hand;                         // it is scratched by hand as long as cross is held
    if (!uses(DO_TAP, now->held)) by_hand = false; else if (rx || ry) by_hand = true;
    if (scratches && uses(DO_TAP, now->held) && !by_hand) {
        scratch(g_finger ? seconds : 0);
        touch_finger(true, (int)g_pad.x, (int)g_pad.y);
        g_finger = true;
        return;
    }
    if (rx || ry) {
        if (g_pad.part) { const Area a = seen_of(&g_spots[g_pad.spot]); g_pad.x = a.x + a.w / 2; g_pad.y = a.y + a.h / 2; pick(-1); }
        g_pad.free = true;
        g_jump.on = false;
        collect_none();
        g_pad.x = fminf(fmaxf(g_pad.x + rx * (float)g_w * 0.9f * seconds, 8), (float)g_w - 8);
        g_pad.y = fminf(fmaxf(g_pad.y + ry * (float)g_w * 0.9f * seconds, 8), (float)g_h - 8);
        if (g_finger) touch_finger(true, (int)g_pad.x, (int)g_pad.y);
    }

    // The buttons
    if (g_finger) {
        if (!uses(DO_TAP, now->held)) { touch_finger(false, 0, 0); g_finger = false; }
        return;
    }
    int dx, dy;
    const bool edits = place == EDIT && hud_edits();
    if (!edits) g_menu.held = false;
    if (selects || (edits && use_edit_cross(pressed, now->held, ms))) {}
    else if (place == TOWN && pad_cross_wanted() && !g_others && !hud_tasks_open() && !only_one_thing() && !someone_talks() && (g_cross || g_had_cross)) use_cross(pressed, now->held, ms);
    else if (!(place == HOLDING && laying()) && direction(now, place == WINDOW, ms, &dx, &dy)) go(dx, dy);
    g_had_cross = place == TOWN && (g_cross || g_had_cross) && !only_one_thing();
    if (g_collect.all) { collect_all(); return; }
    if (late) { late = false; pressed |= 1u << pad_button(DO_TAP); }
    for (int u = 0; u < PAD_USES; u++) {
        if (!uses((PadUse)u, pressed)) continue;
        // The first press after the screen was touched only shows where the pointer is; in a window and when someone talks it counts at once
        if (u == DO_TAP && appears && place != WINDOW && !someone_talks()) continue;
        do_use((PadUse)u);
        if (u == DO_TAP && g_finger && at_release) { g_finger = false; g_tap = 4; }
        break;
    }
    if (place == EDIT && photo_button() != PAD_NONE && (pressed & 1u << photo_button())) tap_named("ScreenshotButton");
    if (place == WINDOW) { if (uses(DO_ZOOM_IN, pressed)) turn_page(1); else if (uses(DO_ZOOM_OUT, pressed)) turn_page(-1); }
    else {
        const bool in = uses(DO_ZOOM_IN, now->held), out = edits ? ms < g_menu.zoom_until : uses(DO_ZOOM_OUT, now->held);
        if (in != out) g_map.closer = expf(in ? 1.1f * seconds : -1.1f * seconds);
    }
}

bool pad_touch(bool down, int x, int y) {
    static bool was;
    const HudBox b = hud_box(CELL_UP);
    if (!down) { was = false; const bool ours = g_tile; g_tile = g_tile_before = false; return ours; }
    if (!was) g_tile = g_cross && !hud_tasks_open() && x >= b.x && y >= b.y && x < b.x + b.w && y < b.y + b.h;
    was = true;
    return g_tile;
}

void pad_rest(void) {
    g_others = g_pieces.on = g_jump.on = false;
    collect_none();
    if (!g_pad.on) return;
    touch_finger(false, 0, 0);                   // whatever it was doing
    g_tap = g_drag.steps = g_drag.wait = 0;
    g_into_list = 0;
    g_wanted.until = 0;
    g_pad.on = g_finger = false;
}

// The arrow, or the cross, that closes a window. NULL: none that is known
static const Spot *way_back(void) {
    static const char *const names[] = { "CloseButton", "BackButton", "ExitButton", "DismissButton" };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) { const Spot *s = named(names[i]); if (s && can_be_seen(s) && !is_around(s)) return s; }
    if (!is_open(STORE)) return NULL;            // (the store and the inventory: its parts have no names. The arrow is the first in the upper row)
    const Spot *best = NULL;
    float top = 1e9f;
    for (int i = 0; i < g_n; i++) if (g_spots[i].in_list < 0 && !g_spots[i].list && !g_spots[i].slider && can_be_seen(&g_spots[i]) && !is_around(&g_spots[i])) top = fminf(top, seen_of(&g_spots[i]).y);
    for (int i = 0; i < g_n; i++) {
        const Spot *s = &g_spots[i];
        if (s->in_list >= 0 || s->list || s->slider || !can_be_seen(s) || is_around(s) || seen_of(s).y > top + (float)g_h * 0.09f || s->w > g_w / 10) continue;
        if (!best || s->x < best->x) best = s;
    }
    return best;
}
static void sign_at(PadView *v, PadButton b, float x, float y) {
    if (b == PAD_NONE) return;
    for (size_t i = 0; i < sizeof v->sign / sizeof *v->sign; i++) {
        if (v->sign[i].on) continue;
        v->sign[i].on = true; v->sign[i].button = b; v->sign[i].x = (int)x; v->sign[i].y = (int)y;
        return;
    }
}
static void sign_on(PadView *v, PadUse use, const Spot *s) {                 // at its upper right corner
    if (!s || !can_be_seen(s)) return;
    const Spot tile = spots_seen(s);
    sign_at(v, pad_button(use), (float)(tile.x + tile.w) - 5 * size_here(), (float)tile.y + 5 * size_here());
}
// Above it, so that nothing of it is covered; below, when it is at the upper edge
static void sign_over(PadView *v, PadUse use, const Spot *s) {
    if (!s || !can_be_seen(s)) return;
    const Spot tile = spots_seen(s);
    const float away = 10 * size_here(), y = (float)tile.y - away;
    sign_at(v, pad_button(use), (float)tile.x + (float)tile.w / 2, y > away ? y : (float)(tile.y + tile.h) + away);
}
// Which button of the Vita does the same as a button of the game: written on it, for whoever plays with the D-pad
static void signs_of_edit(PadView *v) {
    if (g_pad.place == EDIT) {
        const Spot *leave = selecting() ? way_out_of_selecting() : named("DecorExitButton");
        if (leave) { const Spot tile = spots_seen(leave); sign_at(v, pad_button(DO_BACK), (float)(tile.x + tile.w) + 16, (float)tile.y + (float)tile.h / 2); }
        if (pad_way(WAY_PICK) && !selecting()) sign_on(v, DO_MOVE, named("TileSideBarButton"));
        const Spot *camera = named("ScreenshotButton");
        if (camera && photo_button() != PAD_NONE) { const Spot tile = spots_seen(camera); sign_at(v, photo_button(), (float)(tile.x + tile.w), (float)tile.y); }
        if (!hud_edits() || pad_button(DO_ZOOM_OUT) == PAD_NONE || !pad_way(WAY_PICK)) return;
        const HudBox m = hud_middle();
        v->edit_x = m.x; v->edit_y = m.y; v->edit_size = m.w;
        v->edit_button = pad_button(DO_ZOOM_OUT);
        v->edit_held = g_menu.held;
    } else if (g_pad.place == HOLDING) {
        sign_over(v, DO_TAP, named("MoveConfirmButton"));
        if (!laying()) { sign_over(v, DO_TURN, named("MoveFlipButton")); sign_over(v, DO_STORE, named("MoveInventoryButton")); }
        sign_over(v, DO_BACK, named("MoveCancelButton"));
    }
}
// In a window nothing is written on its buttons (up to 0.4.5 it was: large signs over small pictures). What is picked has its yellow frame, and a line at the bottom says the rest
static void line_of_window(PadView *v) {
    v->in_window = true;
    if (can_scratch()) {
        v->at_top = true;                        // (at the bottom is what there is to win)
        v->tips[v->tip_count++] = (PadTip){ pad_button(DO_TAP), "Hold it: scratch" };
        v->tips[v->tip_count++] = (PadTip){ pad_button(DO_BACK), "Back" };
        return;
    }
    for (int i = 0; i < g_n && !v->at_top; i++) if (can_be_picked(i) && g_spots[i].in_list < 0) {
        const Area a = seen_of(&g_spots[i]);
        v->at_top = a.y + a.h > (float)g_h * 0.94f && a.x < (float)g_w * 0.64f && a.x + a.w > (float)g_w * 0.36f;
    }
    if (pad_way(WAY_PICK)) v->tips[v->tip_count++] = (PadTip){ PAD_UP, "Choose" };
    v->tips[v->tip_count++] = (PadTip){ pad_button(DO_TAP), "OK" };
    if (way_back() || !someone_talks()) v->tips[v->tip_count++] = (PadTip){ pad_button(DO_BACK), "Back" };
    // A list that goes on: L and R turn its pages
    int list = -1;
    for (int i = 0; i < g_n && list < 0; i++) if (can_be_picked(i)) list = g_spots[i].in_list;
    if (list < 0) return;
    const Area seen = cut(all_of(&g_spots[list]), (Area){ 0, 0, (float)g_w, (float)g_h });
    bool more = false;
    for (int i = 0; i < g_n && !more; i++) if (g_spots[i].in_list == list) {
        const Area a = all_of(&g_spots[i]);
        more = a.x + a.w / 2 < seen.x || a.y + a.h / 2 < seen.y || a.x + a.w / 2 > seen.x + seen.w || a.y + a.h / 2 > seen.y + seen.h;
    }
    if (!more) return;
    v->tips[v->tip_count++] = (PadTip){ pad_button(DO_ZOOM_OUT), "" };
    v->tips[v->tip_count++] = (PadTip){ pad_button(DO_ZOOM_IN), "Page" };
}

PadView pad_view(void) {
    enum { SHOWN_MS = 5000, TIPS_MS = 6000 };
    PadView v = { .what = VIEW_NOTHING, .size = size_here() };
    if (!g_base || game_stage() != GAME_IN_TOWN) return v;
    if (tour_says()) {
        v.in_window = v.at_top = true;
        v.tips[v.tip_count++] = tour_on() ? (PadTip){ PAD_CIRCLE, tour_says() } : (PadTip){ PAD_START, tour_says() };
        return v;
    }
    if (pad_cross_wanted() && (g_pad.place == EDIT || g_pad.place == HOLDING)) signs_of_edit(&v);
    if (g_cross && !hud_tasks_open()) {
        const HudBox b = hud_box(CELL_UP);
        v.cross = true;
        v.collecting = g_collect.part || g_collect.all;
        v.cross_x = b.x;
        v.cross_y = b.y;
        v.cross_size = b.w;
        v.cross_step = hud_middle().y - b.y;
    }
    if (g_cross) { sign_on(&v, DO_MOVE, numbered(hud_button_of(0))); sign_on(&v, DO_BUILD, numbered(hud_button_of(1))); }
    if (g_cross && hud_tasks_open()) sign_on(&v, DO_BACK, named("TasksButton"));                    // the row of tasks: this button puts it away
    if (!g_pad.on) return v;
    const uint64_t ms = plat_ms();
    const bool lately = ms - g_pad.used < SHOWN_MS;
    if (g_pad.part && g_pad.spot < 0) return v;
    if (g_collect.part) {              // (what can be touched is much larger than what is seen)
        v.what = VIEW_FRAME;
        v.w = v.h = 40;
        v.x = (int)(g_collect.at.x + g_collect.at.w / 2) - 20;
        v.y = (int)(g_collect.at.y + g_collect.at.h / 2) - 20;
    }
    else if (g_pad.part) {
        const Spot *s = &g_spots[g_pad.spot], picture = spots_seen(s);
        Area a = cut(all_of(&picture), (Area){ 0, 0, (float)g_w, (float)g_h });
        if (s->in_list >= 0) a = cut(a, all_of(&g_spots[s->in_list]));
        if (a.w < 6 || a.h < 6) a = seen_of(s);
        if (a.w >= 6 && a.h >= 6 && (lately || g_pad.place == WINDOW)) { v.what = VIEW_FRAME; v.x = (int)a.x; v.y = (int)a.y; v.w = (int)a.w; v.h = (int)a.h; }
    } else if (lately && (g_pad.place != HOLDING || g_pad.free)) { v.what = VIEW_POINTER; v.x = (int)g_pad.x; v.y = (int)g_pad.y; }

    enum { IF_CROSS = 1, NO_CROSS = 2, IF_OTHERS = 4, NO_OTHERS = 8 };
    static const struct { PadPlace place; int use; const char *text; int only; } tips[] = {
        { TOWN, DO_TAP, "Tap", 0 }, { TOWN, -1, "Quick menu", IF_CROSS | NO_OTHERS }, { TOWN, DO_TASKS, "Other buttons", IF_CROSS | NO_OTHERS },
        { TOWN, DO_BUILD, "Build", NO_CROSS }, { TOWN, DO_MOVE, "Move", NO_CROSS }, { TOWN, DO_TASKS, "Tasks", NO_CROSS },
        { TOWN, -1, "Buttons", NO_CROSS }, { TOWN, -1, "Buttons", IF_CROSS | IF_OTHERS }, { TOWN, DO_BACK, "Done", IF_CROSS | IF_OTHERS },
        { EDIT, DO_TAP, "Pick up", NO_OTHERS }, { EDIT, -1, "Next building", IF_CROSS | NO_OTHERS }, { EDIT, DO_MOVE, "Roads, pads", NO_OTHERS },
        { EDIT, DO_ZOOM_OUT, "+ D-pad: menu", IF_CROSS | NO_OTHERS },
        { EDIT, DO_TAP, "Tap", IF_OTHERS }, { EDIT, -1, "Buttons", IF_OTHERS }, { EDIT, DO_BACK, "Done", 0 }, { EDIT, -1, "Buttons", NO_CROSS },
        { HOLDING, -1, "Move", 0 }, { HOLDING, DO_TURN, "Turn", 0 }, { HOLDING, DO_TAP, "Put down", 0 }, { HOLDING, DO_STORE, "Put away", 0 }, { HOLDING, DO_BACK, "Cancel", 0 } };
    const bool cross = g_pad.place == TOWN ? g_cross || g_had_cross : pad_cross_wanted();
    if (g_pad.place == WINDOW && !someone_talks()) line_of_window(&v);
    else if (g_pad.place == TOWN && someone_talks()) v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), "Next" };
    else if (g_pad.place == TOWN && g_pad.part && only_one_thing()) v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), "Tap" };
    else if (g_pad.place == EDIT && selecting()) {
        v.tips[v.tip_count++] = (PadTip){ PAD_UP, "Move the pointer" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), "Hold it: draw the area" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_BACK), "Back" };
    } else if (g_pad.place == HOLDING && laying()) {
        v.tips[v.tip_count++] = (PadTip){ PAD_UP, laying_draws() ? "Draw it. Hold: faster" : "Move" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), laying_draws() ? "Done" : "Start here" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_BACK), "Cancel" };
    } else if (g_pad.place == EDIT && g_pieces.on) {
        v.tips[v.tip_count++] = (PadTip){ PAD_UP, "Choose" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), "Take it" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_BACK), "Back to the buildings" };
    } else if (g_collect.part) {
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_TAP), "Take it" };
        v.tips[v.tip_count++] = (PadTip){ PAD_UP, "Next.   Hold: all" };
        v.tips[v.tip_count++] = (PadTip){ pad_button(DO_BACK), "Stop" };
    } else if (g_pad.place == HOLDING || g_others || ms - g_pad.since < TIPS_MS)
        for (size_t i = 0; i < sizeof tips / sizeof *tips; i++) {
            const int o = tips[i].only;
            if (tips[i].use == DO_TURN && group_picked() && !named("MoveFlipButton")) continue;
            if (tips[i].place != g_pad.place || (o & IF_CROSS && !cross) || (o & NO_CROSS && cross) || (o & IF_OTHERS && !g_others) || (o & NO_OTHERS && g_others)) continue;
            if (v.tip_count < (int)(sizeof v.tips / sizeof *v.tips)) v.tips[v.tip_count++] = (PadTip){ tips[i].use < 0 ? PAD_UP : pad_button((PadUse)tips[i].use), tips[i].text };
        }
    int n = 0;                                   // (not those that no button does)
    for (int i = 0; i < v.tip_count; i++) if (v.tips[i].button != PAD_NONE && (v.tips[i].button != PAD_UP || pad_way(WAY_PICK))) v.tips[n++] = v.tips[i];
    v.tip_count = n;
    return v;
}

void pad_apply(const SoModule *m, int width, int height) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { CAMERA_FRAME, { 0xe92d4df0u, 0xe28db018u, 0xe24dd010u, 0xe1a04000u } }, { MOVE_IT, { 0xe92d4df0u, 0xe28db018u, 0xe24dd018u, 0xe1a06001u } },
        { EDIT_BEGINS, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { EDIT_ENDS, { 0xe92d4c70u, 0xe28db010u, 0xe1a04000u, 0xe59f049cu } },
        { GROUP_ANY, { 0xe5902018u, 0xe1a01000u, 0xe3a00001u, 0xe3520000u } }, { GROUP_ROADS, { 0xe5901164u, 0xe5900168u, 0xe1500001u, 0x03a00000u } },
        { GROUP_MOVE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd074u, 0xe59f74c4u } }, { NEXT, { 0xe5901000u, 0xe3510000u, 0x0a000004u, 0xe1a00001u } } };
    g_w = width;
    g_h = height;
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++) {
        if (!memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) continue;
        LOGW("pad", "no controls with the buttons: the library is not the one they were written for");
        return;
    }
    g_camera_frame = (void (*)(Camera *, void *))so_hook_keep(m->base + CAMERA_FRAME, (void *)camera_frame);
    g_edit_begins = (void (*)(void *))so_hook_keep(m->base + EDIT_BEGINS, (void *)edit_begins);
    g_edit_ends = (void (*)(void *))so_hook_keep(m->base + EDIT_ENDS, (void *)edit_ends);
    g_base = m->base;
}
