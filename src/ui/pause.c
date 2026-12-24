// See pause.h.
#include "pause.h"
#include "../core/settings.h"
#include "../game/donuts.h"
#include "../game/events.h"
#include <stdio.h>
#include <string.h>

// The game's buttons have a fixed size in its own pixels: on a screen of fewer pixels they are bigger. Its picture is drawn in all the
// pixels the Vita has all the same (gl_vita.c), or in the game's own number, which is less work for the console.
static const struct { const char *name; ScreenSize size; } g_sizes[] = {
    { "normal", { 960, 544 } }, { "big", { 720, 408 } }, { "very big", { 640, 368 } } };
enum { SIZES = 3, BIG = 1, DONUTS = 1000 };
static int size_set(void) { const int k = settings_number("buttons", BIG); return k < 0 || k >= SIZES ? BIG : k; }
static bool sharp_set(void) { return settings_number("sharp-picture", 1) != 0; }
static int look_set(void) { const int k = settings_number("menu-look", 0); return k < 0 || k >= UI_LOOKS ? 0 : k; }
ScreenSize pause_game_size(void) { return g_sizes[size_set()].size; }
ScreenSize pause_picture_size(void) { return sharp_set() ? g_sizes[0].size : pause_game_size(); }

// The rows of MAIN. In the game all but BACK; before it only those that make sense there
enum { GO_ON, BACK, WHICH_EVENT, GET_DONUTS, BUTTONS, SCREEN, PICTURE, PERFORMANCE, SIZE, TIPS, FPS, LOOK, OTHER_TOWN, CLOSE, ITEMS };
static const uint8_t g_signs[ITEMS] = { UI_GO_ON, UI_GO_ON, UI_EVENT, UI_DONUT, UI_CONTROLS, UI_TOUCH, UI_PICTURE, UI_FPS, UI_SIZE, UI_TIPS, UI_FPS, UI_LOOK, UI_TOWN, UI_CLOSE };
static uint8_t g_items[ITEMS];                   // what is in which row
static bool g_before;                            // no town is open yet
typedef enum { MAIN, EVENT, CONTROLS, STICKS, RESTART, PAGES } PageName;
enum { TO_STICKS, WAYS, FIXED = WAYS + PAD_WAYS };                           // the first rows of CONTROLS: a page of its own; then sticks and D-pad, on or off
enum { SLIDERS = 4, SWAPPED = SLIDERS, STICKS_USUAL, STICK_ROWS };           // the rows of STICKS
_Static_assert((int)STICK_STEPS == (int)UI_STEPS, "a slider has as many steps as a stick");
static UiView g_view[PAGES];
static PageName g_page;
static struct { int size, event; bool sharp; } g_began;
static int g_donuts;
static bool g_waits;                             // for the new button of the row that is picked in CONTROLS

static void row(PageName p, int i, const char *text, const char *value) {
    snprintf(g_view[p].row[i].text, sizeof g_view[p].row[i].text, "%s", text);
    snprintf(g_view[p].row[i].value, sizeof g_view[p].row[i].value, "%s", value);
}
static const char *key_text(PadButton b) {       // its picture, for texts
    static const char *const keys[PAD_BUTTONS] = {
        [PAD_UP] = UI_DPAD, [PAD_RIGHT] = UI_DPAD, [PAD_DOWN] = UI_DPAD, [PAD_LEFT] = UI_DPAD, [PAD_CROSS] = UI_CROSS, [PAD_CIRCLE] = UI_CIRCLE,
        [PAD_SQUARE] = UI_SQUARE, [PAD_TRIANGLE] = UI_TRIANGLE, [PAD_L] = UI_L, [PAD_R] = UI_R, [PAD_SELECT] = UI_SELECT, [PAD_START] = UI_START };
    return b < PAD_BUTTONS ? keys[b] : "";
}
static const char *key_of(PadUse use) { return key_text(pad_button(use)); }

static bool has(PadUse use) { return pad_button(use) != PAD_NONE; }
const char *pause_tip(unsigned n) {              // what the buttons do, one after the other; without what no button does
    static char text[96];
    for (;; n++) switch (n % 7) {
    case 0: return "In the game, " UI_START " opens the menu.";
    case 1:
        if (!pad_way(WAY_MAP) || !has(DO_ZOOM_OUT) || !has(DO_ZOOM_IN)) break;
        snprintf(text, sizeof text, "%s moves the map.   %s %s zoom out and in.", stick_of(WAY_MAP) ? UI_RIGHT_STICK : UI_LEFT_STICK, key_of(DO_ZOOM_OUT), key_of(DO_ZOOM_IN));
        return text;
    case 2:
        if (!pad_way(WAY_PICK) || !has(DO_TAP) || !has(DO_BACK)) break;
        if (pad_cross_wanted()) {
            snprintf(text, sizeof text, UI_DPAD " up: collect.   Left: friends.   Down: tasks.");
            return text;
        }
        snprintf(text, sizeof text, UI_DPAD " picks a button.   %s taps.   %s goes back.", key_of(DO_TAP), key_of(DO_BACK));
        return text;
    case 3:
        if (!has(DO_BUILD) || !has(DO_TASKS)) break;
        if (pad_cross_wanted()) {
            snprintf(text, sizeof text, "%s opens the store.   Hold " UI_DPAD " up to collect all.", key_of(DO_BUILD));
            return text;
        }
        snprintf(text, sizeof text, "%s opens the store.   %s shows the tasks.", key_of(DO_BUILD), key_of(DO_TASKS));
        return text;
    case 4:
        if (!has(DO_MOVE)) break;
        snprintf(text, sizeof text, "%s is for moving buildings.", key_of(DO_MOVE));
        return text;
    case 5:
        if (!pad_way(WAY_PICK) || !has(DO_TURN) || !has(DO_TAP)) break;
        snprintf(text, sizeof text, "Then " UI_DPAD " moves it, %s turns it, %s puts it down.", key_of(DO_TURN), key_of(DO_TAP));
        return text;
    default:
        if (pad_way(WAY_POINTER)) return stick_of(WAY_POINTER) ? UI_RIGHT_STICK " moves a pointer to anywhere else." : UI_LEFT_STICK " moves a pointer to anywhere else.";
    }
}
static bool needs_restart(void) { return size_set() != g_began.size || sharp_set() != g_began.sharp || events_chosen() != g_began.event; }

static void fill(void) {                         // the rows, as things are now
    char text[40];
    const char *now = events_now();
    const int chosen = events_chosen();
    snprintf(text, sizeof text, "%s", events_name(chosen));
    if (chosen == 0 && now && chosen == g_began.event) snprintf(text, sizeof text, "%s, %s", events_name(0), now);
    int rows = 0;
#define ITEM(what, text, value) do { g_items[rows] = what; g_view[MAIN].row[rows].icon = g_signs[what]; row(MAIN, rows++, text, value); } while (0)
    if (g_before) ITEM(BACK, "Back to my towns", ""); else ITEM(GO_ON, "Go on playing", "");
    ITEM(WHICH_EVENT, "Event", text);
    if (g_donuts) snprintf(text, sizeof text, "+ %d", g_donuts); else snprintf(text, sizeof text, "%d for free", DONUTS);
    if (!g_before) ITEM(GET_DONUTS, "Get donuts", text);
    ITEM(BUTTONS, "Controls", "which button does what");
    ITEM(SCREEN, "Screen buttons", pad_cross_wanted() ? "D-pad" : "touch");
    ITEM(PICTURE, "Picture", sharp_set() ? "sharp" : "less work for the Vita");
    ITEM(PERFORMANCE, "Performance mode", settings_number("performance", 1) ? "on" : "off");
    ITEM(SIZE, "The game's buttons", g_sizes[size_set()].name);
    ITEM(TIPS, "Control tips", settings_number("tips", 1) ? "on" : "off");
    ITEM(FPS, "Frame counter", settings_number("show-fps", 0) ? "on" : "off");
    ITEM(LOOK, "Menu look", player_look_name(look_set()));
    if (!g_before) { ITEM(OTHER_TOWN, "Another town", "saves this one"); ITEM(CLOSE, "Save and close", ""); }
#undef ITEM
    g_view[MAIN].n = rows;
    g_view[MAIN].title = g_before ? "Options" : "Paused";
    g_view[MAIN].hint = g_before ? (sharp_set() != g_began.sharp ? "For the picture the app starts anew when you play." : UI_CROSS " change      " UI_CIRCLE " back to my towns")
                        : needs_restart() ? "This comes after a restart (asked when you go on)." : UI_CROSS " choose      " UI_CIRCLE " back to the game";

    int n = 0;
    for (; n < events_count() && n < UI_ROWS; n++) row(EVENT, n, events_name(n), n == chosen ? "chosen" : now && !strcmp(now, events_name(n)) ? "on now" : "");
    g_view[EVENT].n = n;
    g_view[EVENT].icon = UI_EVENT;
    g_view[EVENT].title = "Event";
    g_view[EVENT].hint = "The game wants a town of level 15 for them.";

    static const char *const sticks[2] = { UI_LEFT_STICK, UI_RIGHT_STICK };
    row(CONTROLS, TO_STICKS, "Sticks", "speed, drift, swap");
    row(CONTROLS, WAYS + WAY_MAP, "Move the map", pad_way(WAY_MAP) ? sticks[stick_of(WAY_MAP)] : "none");
    row(CONTROLS, WAYS + WAY_POINTER, "Move the pointer", pad_way(WAY_POINTER) ? sticks[stick_of(WAY_POINTER)] : "none");
    row(CONTROLS, WAYS + WAY_PICK, "Pick; move a building", pad_way(WAY_PICK) ? UI_DPAD : "none");
    for (int i = 0; i < PAD_USES; i++)
        row(CONTROLS, FIXED + i, pad_use_name((PadUse)i), g_waits && g_view[CONTROLS].at == FIXED + i ? "press a button" : has((PadUse)i) ? key_of((PadUse)i) : "none");
    row(CONTROLS, FIXED + PAD_USES, "All as at first", "");
    g_view[CONTROLS].n = FIXED + PAD_USES + 1;
    g_view[CONTROLS].icon = UI_CONTROLS;
    g_view[CONTROLS].title = "Controls";
    g_view[CONTROLS].hint = g_waits ? "The next button is the new one.  " UI_START " leaves it as it is." : UI_CROSS " change     " UI_SQUARE " remove     " UI_CIRCLE " back";

    static const char *const names[SLIDERS] = { UI_LEFT_STICK " speed", UI_RIGHT_STICK " speed", UI_LEFT_STICK " drift guard", UI_RIGHT_STICK " drift guard" };
    for (int i = 0; i < SLIDERS; i++) {
        snprintf(text, sizeof text, "%d%%", stick_percent(i % 2, (StickSetting)(i / 2)));
        row(STICKS, i, names[i], text);
        g_view[STICKS].row[i].slider = 1 + stick_step(i % 2, (StickSetting)(i / 2));
    }
    row(STICKS, SWAPPED, "Swap the sticks", sticks_swapped() ? "yes" : "no");
    row(STICKS, STICKS_USUAL, "All as at first", "");
    g_view[STICKS].n = STICK_ROWS;
    g_view[STICKS].icon = UI_CONTROLS;
    g_view[STICKS].title = "Sticks";
    const int at = g_view[STICKS].at;
    g_view[STICKS].hint = at < 2 ? UI_DPAD " left and right change it.   " UI_CIRCLE " back" : at < SLIDERS ? "A stick that drifts: more, until it stands still." :
                          at == SWAPPED ? (sticks_swapped() ? UI_LEFT_STICK " moves the pointer, " UI_RIGHT_STICK " the map." : UI_LEFT_STICK " moves the map, " UI_RIGHT_STICK " the pointer.") : UI_CROSS " choose     " UI_CIRCLE " back";

    row(RESTART, 0, "Later", "");
    row(RESTART, 1, "Yes, save and restart", "");
    g_view[RESTART].n = 2;
    g_view[RESTART].icon = UI_CLOSE;
    g_view[RESTART].title = "Restart for it now?";
}

// What this run of the app was started with. Before a town is open the size and the event can still be changed (menu.c), the picture can't
static void remember_start(void) {
    static bool known;
    if (known) return;
    known = true;
    g_began.size = size_set();
    g_began.sharp = sharp_set();
    g_began.event = events_chosen();
}
void pause_town_opens(void) { remember_start(); g_began.size = size_set(); g_began.event = events_chosen(); }
bool pause_starts_anew(void) { remember_start(); return sharp_set() != g_began.sharp || (!sharp_set() && size_set() != g_began.size); }

static void open(bool before) {
    memset(g_view, 0, sizeof g_view);
    remember_start();
    g_before = before;
    g_page = MAIN;
    g_donuts = 0;
    g_waits = false;
    fill();
}
void pause_open(void) { open(false); }
void pause_open_before(void) { open(true); }
const UiView *pause_view(const char *corner) { g_view[g_page].corner = corner; return &g_view[g_page]; }

static void turn(const char *setting, int now) { settings_set_number(setting, !now); }

static PauseAnswer press_main(unsigned in) {
    UiView *v = &g_view[MAIN];
    const bool yes = in & UI_IN_YES, sideways = in & (UI_IN_LEFT | UI_IN_RIGHT);
    if (in & (UI_IN_BACK | UI_IN_START)) v->at = 0;
    else if (!yes && !sideways) return PAUSE_STAYS;
    const int item = g_items[v->at];
    switch (item) {
    case SCREEN: pad_cross_want(!pad_cross_wanted()); return PAUSE_STAYS;
    case PICTURE: turn("sharp-picture", sharp_set()); return PAUSE_STAYS;
    case PERFORMANCE: turn("performance", settings_number("performance", 1) != 0); return PAUSE_STAYS;
    case SIZE: settings_set_number("buttons", (size_set() + (in & UI_IN_LEFT ? SIZES - 1 : 1)) % SIZES); return PAUSE_STAYS;
    case TIPS: turn("tips", settings_number("tips", 1) != 0); return PAUSE_STAYS;
    case LOOK: {
        const int look = (look_set() + (in & UI_IN_LEFT ? UI_LOOKS - 1 : 1)) % UI_LOOKS;
        settings_set_number("menu-look", player_look(look) ? look : 0);
        return PAUSE_STAYS;
    }
    case FPS: turn("show-fps", settings_number("show-fps", 0) != 0); return PAUSE_STAYS;
    default: break;
    }
    if (sideways) return PAUSE_STAYS;
    switch (item) {
    case BACK: return PAUSE_GOES_ON;
    case WHICH_EVENT: g_page = EVENT; g_view[EVENT].at = events_chosen(); return PAUSE_STAYS;
    case GET_DONUTS: if (donuts_give(DONUTS)) g_donuts += DONUTS; return PAUSE_STAYS;
    case BUTTONS: g_page = CONTROLS; return PAUSE_STAYS;
    case OTHER_TOWN: settings_set_number("ask-town", 1); return PAUSE_RESTARTS;
    case CLOSE: return PAUSE_CLOSES;
    default: break;
    }
    if (!needs_restart()) return PAUSE_GOES_ON;
    g_page = RESTART;
    g_view[RESTART].at = 0;
    return PAUSE_STAYS;
}

static void press_sticks(unsigned in, int at) {
    const bool yes = in & UI_IN_YES;
    const int by = (in & UI_IN_RIGHT ? 1 : 0) - (in & UI_IN_LEFT ? 1 : 0);
    if (at < SLIDERS) stick_set(at % 2, (StickSetting)(at / 2), stick_step(at % 2, (StickSetting)(at / 2)) + by);
    else if (at == SWAPPED && (yes || by)) sticks_swap(!sticks_swapped());
    else if (at == STICKS_USUAL && yes) sticks_usual();
}

PauseAnswer pause_press(unsigned in, int where) {
    UiView *v = &g_view[g_page];
    if (g_waits) { if (in || where != UI_NOTHING) { g_waits = false; fill(); } return PAUSE_STAYS; }
    if (where <= UI_SLIDER) {                    // a finger on a slider
        const int i = (UI_SLIDER - where) / 16;
        if (g_page != STICKS || i >= SLIDERS) return PAUSE_STAYS;
        v->at = i;
        stick_set(i % 2, (StickSetting)(i / 2), (UI_SLIDER - where) % 16);
        fill();
        return PAUSE_STAYS;
    }
    if (where != UI_NOTHING) in |= ui_from_touch(v, where);
    if (!in) return PAUSE_STAYS;
    if (ui_move(v, in)) { if (g_page == STICKS) fill(); return PAUSE_STAYS; }                         // (each row has its own line of help)
    PauseAnswer answer = PAUSE_STAYS;
    if (g_page == MAIN) answer = press_main(in);
    else if (g_page == RESTART) { if (in & (UI_IN_YES | UI_IN_BACK)) answer = (in & UI_IN_YES) && v->at == 1 ? PAUSE_RESTARTS : PAUSE_GOES_ON; }
    else if (in & (UI_IN_BACK | UI_IN_START)) g_page = g_page == STICKS ? CONTROLS : MAIN;
    else if (g_page == STICKS) press_sticks(in, v->at);
    else if (in & UI_IN_YES) {
        if (g_page == EVENT) { events_choose(v->at); g_page = MAIN; }
        else if (v->at == TO_STICKS) { g_page = STICKS; g_view[STICKS].at = 0; }
        else if (v->at == v->n - 1) pad_choose_usual();
        else if (v->at >= FIXED) g_waits = true;
        else pad_way_set((PadWay)(v->at - WAYS), true);
    } else if ((in & UI_IN_NEW) && g_page == CONTROLS && v->at >= WAYS && v->at < v->n - 1) {                             // square: nothing does it from now on
        if (v->at < FIXED) pad_way_set((PadWay)(v->at - WAYS), false); else pad_choose_none((PadUse)(v->at - FIXED));
    }
    fill();
    return answer;
}
bool pause_wants_button(void) { return g_waits; }
void pause_button(PadButton b) {
    if (!g_waits) return;
    g_waits = false;
    if (b >= PAD_CROSS && b < PAD_START) pad_choose((PadUse)(g_view[CONTROLS].at - FIXED), b);
    fill();
}
