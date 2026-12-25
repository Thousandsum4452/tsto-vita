// The game's own buttons around the town, put where they are at hand for the D-pad.
//
//        [collect]                                            The tasks, the friends and the daily tasks are the game's own buttons with everything
//   [friends]  [daily]                [move] [build]           on them: pictures, numbers, what a finger does. They are only moved. In their place to
//         [tasks]             [level, money, donuts]           the lower left was the bar with the level, which goes to the right. "Collect" is ours
//                                                              (signs.c); its picture comes from the game's files as well (hudicons.c).
//
// Every part of a window has its place in what it is in (parts.h). The game sets it when it makes the window, and again now and then. So the
// place it gave is remembered, and ours is set again whenever it has changed. Taken away, everything is where the game had it.
//
// While buildings are moved there is a cross as well, of the four buttons the game has in a row there: what the D-pad does when it isn't moving about (pad.c).
//
//        [select]                                            The pieces of road, which the game has right above the first of them, are above the cross.
//   [roads]  [inventory]
//      [put all away]
//
// Not in the tutorial, which points at buttons, nor before there are friends: then all is as the game has it. It clears all of this away
// itself while buildings are moved, and has other windows then.
#include "hud.h"
#include "buttons.h"
#include "parts.h"
#include "size.h"
#include "spots.h"
#include "../core/log.h"
#include <string.h>

#define HUD 0x1a53d20u                           // at 293 to 295: which place in the row have build, friends, move; 255: none
#define TOUCH_LOCK 0x1a4572cu                    // the tutorial's (pad.c)
#define TOWN_CAN_BE_TOUCHED 0xba9b1cu
enum { MAIN_HUD = 2, SIDEBAR = 3, EDITING = 5, ROW = 24, EVENTS = 25, BUILD = 293, FRIENDS = 294, MOVE = 295 };
enum { TILE = 52, GAP = 4, EDGE = 4, IN_ROW = 56, IN_EVENTS = 44, AWAY = -3000 };                      // in the measure of the game's windows: its buttons have a fixed size in it (size.c)
static uintptr_t g_base;
static int g_w;                                  // the screen, in that measure
static bool g_on, g_tasks, g_edits;
static uint32_t g_buttons[CELLS], g_others[2];
static int g_left, g_low;                        // the corner the bar was in

bool hud_edits(void) { return g_on && g_edits; }
bool hud_tasks_open(void) { return g_on && g_tasks; }
uint32_t hud_button(Cell c) { return g_on ? g_buttons[c] : 0; }
uint32_t hud_button_of(int which) { return g_on ? g_others[which] : 0; }

bool hud_has(uint32_t button) {
    if (!g_on || !button) return false;
    for (int i = 0; i < CELLS; i++) if (g_buttons[i] == button) return true;
    return g_others[0] == button || g_others[1] == button;
}

static int row(int r) { return g_low - (2 - r) * (TILE + GAP); }
static int column(int c) { return g_left + c * (TILE + GAP); }
static HudBox cell(Cell c) {
    static const int8_t at[CELLS][2] = { { 1, 0 }, { 2, 1 }, { 1, 2 }, { 0, 1 } };
    return (HudBox){ column(at[c][0]), row(at[c][1]), TILE, TILE };
}
static HudBox on_screen(HudBox b) {
    const float f = size_here();
    return (HudBox){ (int)((float)b.x * f + 0.5f), (int)((float)b.y * f + 0.5f), (int)((float)b.w * f + 0.5f), (int)((float)b.h * f + 0.5f) };
}
HudBox hud_box(Cell c) { return on_screen(cell(c)); }
HudBox hud_middle(void) { return on_screen((HudBox){ column(1), row(1), TILE, TILE }); }

// ---- moving a part ---------------------------------------------------------------------------------------------------------------
typedef struct { Part *part; float x, y, our_x, our_y; bool seen, bigger; } Moved;           // where the game put it, and where we did
static Moved g_moved[96];
static int g_nmoved;
static Moved *known(Part *p) {
    for (int i = 0; i < g_nmoved; i++) if (g_moved[i].part == p) return &g_moved[i];
    if (g_nmoved == (int)(sizeof g_moved / sizeof *g_moved)) return NULL;
    Moved *m = &g_moved[g_nmoved++];
    *m = (Moved){ p, p->place[3], p->place[7], p->place[3], p->place[7], true, false };
    return m;
}
static void shift(Part *p, float dx, float dy) { // from where the game has it
    Moved *m = known(p);
    if (!m) return;
    if (p->place[3] != m->our_x || p->place[7] != m->our_y) { m->x = p->place[3]; m->y = p->place[7]; }
    p->place[3] = m->our_x = m->x + dx;
    p->place[7] = m->our_y = m->y + dy;
    m->seen = true;
}
static void enlarge(Part *p, float by) {         // 1: as it was
    Moved *m = known(p);
    if (!m || (by == 1 && !m->bigger)) return;
    p->place[0] = p->place[5] = by;
    m->bigger = by != 1;
}
static float x_of(Part *p) { const Moved *m = known(p); return !m ? p->place[3] : p->place[3] != m->our_x ? p->place[3] : m->x; }              // the game's
static float y_of(Part *p) { const Moved *m = known(p); return !m ? p->place[7] : p->place[7] != m->our_y ? p->place[7] : m->y; }
static void forget_unseen(void) {
    int n = 0;
    for (int i = 0; i < g_nmoved; i++) if (g_moved[i].seen) { g_moved[n] = g_moved[i]; g_moved[n++].seen = false; }
    g_nmoved = n;
}

// ---- the windows ------------------------------------------------------------------------------------------------------------------
static Part *window(int number) {                // NULL: it isn't open. They are at WINDOWS by their numbers, from 68 on; at 8 of one: what is in it, at 105: it is open
    char *all = *(char **)(g_base + WINDOWS), *w = all ? *(char **)(all + 68 + 4 * number) : NULL;
    return w && w[105] ? *(Part **)(void *)(w + 8) : NULL;
}
static int inside(const Part *p, Part ***first) {
    if (!p || !(p->kind & CONTAINER) || (p->kind & TOUCHED) || !p->parts) return 0;
    *first = p->parts->first;
    return (int)(p->parts->last - p->parts->first);
}
static Part *find(const Part *in, uint32_t name, int depth) {
    Part **p;
    const int n = inside(in, &p);
    for (int i = 0; i < n; i++) {
        if (p[i]->name == name) return p[i];
        Part *deeper = depth > 0 ? find(p[i], name, depth - 1) : NULL;
        if (deeper) return deeper;
    }
    return NULL;
}
static bool shown(const Part *p) {               // it, and all it is in. (What the game has put away for now is still open)
    if (!p) return false;
    for (; p; p = p->parent) if (!p->visible || p->hidden || !p->active) return false;
    return true;
}
static Part *button_in(const Part *item) {       // the first thing in it that can be touched
    Part **p;
    const int n = inside(item, &p);
    for (int i = 0; i < n; i++) if ((p[i]->kind & TOUCHED) && p[i]->owner) return p[i];
    return NULL;
}
// The row: a container with a container for each button
static Part *row_in(Part *in, Part ***items, int *n, int depth) {
    Part **p;
    const int k = inside(in, &p);
    if (k && button_in(p[0])) { *items = p; *n = k; return in; }
    for (int i = 0; i < k && depth > 0; i++) { Part *found = row_in(p[i], items, n, depth - 1); if (found) return found; }
    return NULL;
}
static Part *row_of(int number, Part ***items, int *n) { return row_in(window(number), items, n, 3); }

// ---- the frame ----------------------------------------------------------------------------------------------------------------------
enum { BASE, BOOK, BOOK_ARROW, BOOK_COUNT, BOOK_COUNT_TEXT, BOOK_OVER, COUNT_OVER, BASE_LEFT, BASE_RIGHT, NAMES };
static const char *const g_names[NAMES] = { "InfoBase", "TasksButton", "InfoBaseTasksArrow", "TaskCountBase", "TasksCount", "InfoBaseCornerOverlayIcon", "CountBaseOverlayIcon",
                                            "InfoBaseL", "InfoBaseR" };
static uint32_t g_numbers[NAMES];

static bool tutorial(void) {
    char *lock = *(char **)(g_base + TOUCH_LOCK);
    return lock && !((int (*)(char *, int, int))(g_base + TOWN_CAN_BE_TOUCHED))(lock, 0, 0);
}
static void put_back(void) {                     // (only what is still there: a window that is gone has taken its parts along)
    static const int windows[] = { MAIN_HUD, ROW, EVENTS, EDITING };
    for (int w = 0; w < 4; w++) {
        Part *stack[200], **p;
        int n = 0;
        if (window(windows[w])) stack[n++] = window(windows[w]);
        while (n) {
            const Part *at = stack[--n];
            const int k = inside(at, &p);
            for (int i = 0; i < k; i++) {
                for (int m = 0; m < g_nmoved; m++) if (g_moved[m].part == p[i]) { shift(p[i], 0, 0); enlarge(p[i], 1); }
                if (n < 200) stack[n++] = p[i];
            }
        }
    }
    g_nmoved = 0;
}

static bool arrange(void) {
    Part *hud = window(MAIN_HUD), **items, **events;
    int n = 0, n_events = 0;
    if (!hud) return false;
    if (!g_numbers[0]) for (int i = 0; i < NAMES; i++) g_numbers[i] = spots_number(g_names[i]);
    Part *base = find(hud, g_numbers[BASE], 3), *part[NAMES] = { base };
    if (!shown(base)) return false;
    for (int i = 1; i < NAMES; i++) part[i] = find(base, g_numbers[i], 1);
    Part *bar = row_of(ROW, &items, &n), *top = row_of(EVENTS, &events, &n_events);
    const uint8_t *places = *(const uint8_t **)(g_base + HUD);
    if (!shown(part[BOOK]) || !part[BASE_LEFT] || !part[BASE_RIGHT] || !shown(bar) || !places || places[FRIENDS] >= n || places[BUILD] >= n || places[MOVE] >= n) return false;

    Part *side = window(SIDEBAR), **in_side;
    const int sides = inside(side, &in_side);
    g_tasks = false;
    for (int i = 0; i < sides; i++) g_tasks |= shown(in_side[i]);
    g_left = (int)x_of(part[BASE_LEFT]);
    g_low = (int)y_of(part[BASE_LEFT]);

    // The bar goes to the right, and its book with everything on it to the bottom of the cross. Under the row of tasks it stays where it was:
    // that comes out of it
    const float right = (float)(g_w - EDGE) - (x_of(part[BASE_RIGHT]) + 4), book = (g_tasks ? 0 : (float)(TILE + GAP)) - right;
    shift(base, right, 0);
    static const uint8_t with_book[] = { BOOK, BOOK_ARROW, BOOK_COUNT, BOOK_COUNT_TEXT, BOOK_OVER, COUNT_OVER, BASE_LEFT };
    for (size_t i = 0; i < sizeof with_book; i++) if (part[with_book[i]]) shift(part[with_book[i]], with_book[i] == BOOK_ARROW && !g_tasks ? AWAY : book, 0);

    // Friends come to the left of the cross, the others above the bar
    const float up = -(float)(TILE + GAP);
    shift(bar, 0, up);
    const HudBox left = cell(CELL_LEFT), to_right = cell(CELL_RIGHT);
    float ox = 0, oy = 0;                        // where the row is on the screen
    for (const Part *q = bar; q; q = q->parent) { ox += q->place[3]; oy += q->place[7]; }
    Part *friends = items[places[FRIENDS]];
    shift(friends, g_tasks ? AWAY : (float)left.x + (TILE - IN_ROW) / 2.0f - ox - x_of(friends), (float)left.y + (TILE - IN_ROW) / 2.0f - oy - y_of(friends));
    const Part *b[3] = { button_in(friends), button_in(items[places[MOVE]]), button_in(items[places[BUILD]]) };
    g_buttons[CELL_LEFT] = b[0] ? b[0]->name : 0;
    g_others[0] = b[1] ? b[1]->name : 0;
    g_others[1] = b[2] ? b[2]->name : 0;
    g_buttons[CELL_DOWN] = part[BOOK]->name;
    g_buttons[CELL_UP] = g_buttons[CELL_RIGHT] = 0;

    // The daily tasks are the last of the buttons at the top; those before it move up
    if (shown(top)) {
        int last = -1;
        for (int i = 0; i < n_events; i++) if (shown(events[i]) && button_in(events[i]) && (last < 0 || x_of(events[i]) > x_of(events[last]))) last = i;
        ox = oy = 0;
        for (const Part *q = top; q; q = q->parent) { ox += q->place[3]; oy += q->place[7]; }
        for (int i = 0; i < n_events; i++) {
            if (i == last) {                     // (as big as the others)
                shift(events[i], g_tasks ? AWAY : (float)to_right.x - 2 - ox - x_of(events[i]), (float)to_right.y - 2 - oy - y_of(events[i]));
                enlarge(events[i], (float)(TILE + 4) / IN_EVENTS);
            } else shift(events[i], last >= 0 && x_of(events[i]) < x_of(events[last]) ? IN_EVENTS : 0, 0);
        }
        if (last >= 0) g_buttons[CELL_RIGHT] = button_in(events[last])->name;
    }
    return true;
}

// The buttons of the edit mode: each is a group of its own, with everything that belongs to it
static bool arrange_edit(void) {
    enum { ROADS, SELECT, INVENTORY, ALL_AWAY, GROUPS, PIECES = GROUPS, PARTS };
    static const char *const groups[PARTS] = { "TileSideBarButtonGroup", "showAreaSelectButton_ToggleButtonGroup", "Layout2_InventoryButtonGroup", "Layout2_StoreAllButtonGroup", "TileSideBar" };
    static const char *const buttons[GROUPS] = { "TileSideBarButton", "showAreaSelectButton", "InventoryButton", "StoreAllButton" };
    static const Cell to[GROUPS] = { CELL_LEFT, CELL_UP, CELL_RIGHT, CELL_DOWN };
    static uint32_t group[PARTS], button[GROUPS];
    if (!group[0]) {
        for (int i = 0; i < PARTS; i++) group[i] = spots_number(groups[i]);
        for (int i = 0; i < GROUPS; i++) button[i] = spots_number(buttons[i]);
    }
    const Part *all = window(EDITING);
    Part *part[PARTS], *at[GROUPS];
    if (!all) return false;
    for (int i = 0; i < PARTS; i++) if (!(part[i] = find(all, group[i], 3))) return false;
    for (int i = 0; i < GROUPS; i++) if (!shown(part[i]) || !(at[i] = find(part[i], button[i], 1))) return false;
    g_left = (int)at[ROADS]->place[3] + 1;       // (these stay where they are in their groups)
    g_low = (int)at[ROADS]->place[7] + 1;
    for (int i = 0; i < GROUPS; i++) {
        const HudBox b = cell(to[i]);
        shift(part[i], (float)b.x - 1 - at[i]->place[3], (float)b.y - 1 - at[i]->place[7]);
        g_buttons[to[i]] = button[i];
    }
    shift(part[PIECES], 0, -(float)(TILE + GAP + 1));
    g_others[0] = g_others[1] = 0;
    return true;
}

static int g_screen_w;
bool hud_frame(void) {
    if (!g_base) return false;
    g_w = (int)((float)g_screen_w / size_here());
    const bool wanted = pad_cross_wanted() && !tutorial(), around = wanted && arrange(), edits = wanted && !around && arrange_edit(), on = around || edits;
    if (edits) g_tasks = false;
    g_edits = edits;
    if (on) forget_unseen();
    else if (g_nmoved) put_back();
    if (on != g_on) g_tasks = g_tasks && on;
    return g_on = on;
}

void hud_apply(const SoModule *m, int width, int height) {
    g_screen_w = width;
    (void)height;
    g_base = m && spots_known() ? m->base : 0;
}
