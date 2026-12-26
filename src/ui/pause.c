// See pause.h.
#include "pause.h"
#include "../core/settings.h"
#include "../game/donuts.h"
#include "../game/events.h"
#include "../game/size.h"
#include "../game/tour.h"
#include <stdio.h>
#include <string.h>

// The game's picture has all the points of the screen, or fewer, which is less work for the graphics. (Until 0.4.3 "fewer" were as many as the size of the buttons said, so
// for some there were none less. The setting has a new name, so that everybody starts with the sharp one.)
static const ScreenSize g_all_points = { 960, 544 }, g_fewer = { 720, 408 };
enum { DONUTS = 1000 };
static bool sharp_set(void) { return settings_number("full-picture", 1) != 0; }
ScreenSize pause_picture_size(void) { return sharp_set() ? g_all_points : g_fewer; }
static const char *const g_sizes[SIZES] = { "normal", "bigger", "big", "very big", "huge" };
static int look_set(void) { const int k = settings_number("menu-look", 0); return k < 0 || k >= UI_LOOKS ? 0 : k; }

// What can be in a row of MAIN, CHEATS and VIDEO, with its sign. Before a town is open only those that make sense there
enum { GO_ON, BACK, TO_CHEATS, TO_CONTROLS, TO_VIDEO, LOOK, OTHER_TOWN, CLOSE, GET_DONUTS, WHICH_EVENT, PICTURE, PERFORMANCE, SIZE, FPS, TEST, ITEMS };
static const uint8_t g_signs[ITEMS] = { UI_GO_ON, UI_GO_ON, UI_CHEATS, UI_CONTROLS, UI_VIDEO, UI_LOOK, UI_TOWN, UI_CLOSE, UI_DONUT, UI_EVENT, UI_PICTURE, UI_GO_ON, UI_SIZE, UI_FPS, UI_GO_ON };
static bool g_before;                            // no town is open yet
typedef enum { MAIN, CHEATS, VIDEO, WITH_ITEMS, EVENT = WITH_ITEMS, CONTROLS, STICKS, RESTART, PAGES } PageName;
static uint8_t g_items[WITH_ITEMS][ITEMS];       // what is in which row
enum { SCREEN, TIPS, TO_STICKS, WAYS, FIXED = WAYS + PAD_WAYS };             // the first rows of CONTROLS: two settings, a page of its own; then sticks and D-pad, on or off
enum { SLIDERS = 4, SWAPPED = SLIDERS, STICKS_USUAL, STICK_ROWS };           // the rows of STICKS
_Static_assert((int)STICK_STEPS == (int)UI_STEPS, "a slider has as many steps as a stick");
static UiView g_view[PAGES];
static PageName g_page;
static struct { int event; bool sharp; } g_began;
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
static bool needs_restart(void) { return sharp_set() != g_began.sharp || events_chosen() != g_began.event; }

static void item(PageName p, int what, const char *text, const char *value) {
    UiView *v = &g_view[p];
    g_items[p][v->n] = (uint8_t)what;
    v->row[v->n].icon = g_signs[what];
    v->row[v->n].game_icon = what == PERFORMANCE || what == TEST ? UI_SPEED : 0;
    row(p, v->n++, text, value);
}
static void fill(void) {                         // the rows, as things are now
    char text[40];
    const char *now = events_now();
    const int chosen = events_chosen();
    snprintf(text, sizeof text, "%s", events_name(chosen));
    if (chosen == 0 && now && chosen == g_began.event) snprintf(text, sizeof text, "%s, %s", events_name(0), now);
    for (int p = 0; p < WITH_ITEMS; p++) g_view[p].n = 0;
    if (g_before) item(MAIN, BACK, "Back to my towns", ""); else item(MAIN, GO_ON, "Go on playing", "");
    item(MAIN, TO_CHEATS, "Cheats", g_before ? "events" : "donuts, events");
    item(MAIN, TO_CONTROLS, "Controls", "buttons, sticks, tips");
    item(MAIN, TO_VIDEO, "Video", "picture, speed, size");
    item(MAIN, LOOK, "Menu look", player_look_name(look_set()));
    if (!g_before) { item(MAIN, OTHER_TOWN, "Another town", "saves this one"); item(MAIN, CLOSE, "Save and close", ""); }
    g_view[MAIN].main = true;
    g_view[MAIN].title = g_before ? "Options" : "Paused";
    static const char *const change = UI_CROSS " change      " UI_CIRCLE " back";
    const char *const later = g_before ? (sharp_set() != g_began.sharp ? "For the picture the app starts anew when you play." : NULL) : needs_restart() ? "This comes after a restart (asked when you go on)." : NULL;
    g_view[MAIN].hint = later ? later : g_before ? UI_CROSS " choose      " UI_CIRCLE " back to my towns" : UI_CROSS " choose      " UI_CIRCLE " back to the game";

    char given[40];
    if (g_donuts) snprintf(given, sizeof given, "+ %d", g_donuts); else snprintf(given, sizeof given, "%d for free", DONUTS);
    if (!g_before) item(CHEATS, GET_DONUTS, "Get donuts", given);
    item(CHEATS, WHICH_EVENT, "Event", text);
    g_view[CHEATS].icon = UI_CHEATS;
    g_view[CHEATS].title = "Cheats";
    g_view[CHEATS].hint = later ? later : UI_CROSS " choose      " UI_CIRCLE " back";

    item(VIDEO, PICTURE, "Picture", sharp_set() ? "sharp" : "less work for the Vita");
    item(VIDEO, PERFORMANCE, "Performance mode", settings_number("performance", 1) ? "on" : "off");
    item(VIDEO, SIZE, "The game's buttons", g_sizes[size_chosen()]);
    item(VIDEO, FPS, "Frame counter", settings_number("show-fps", 0) ? "on" : "off");
    if (!g_before) item(VIDEO, TEST, "Speed test", *tour_result() ? tour_result() : "a minute");
    g_view[VIDEO].icon = UI_VIDEO;
    g_view[VIDEO].title = "Video";
    g_view[VIDEO].hint = later ? later : change;

    int n = 0;
    for (; n < events_count() && n < UI_ROWS; n++) row(EVENT, n, events_name(n), n == chosen ? "chosen" : now && !strcmp(now, events_name(n)) ? "on now" : "");
    g_view[EVENT].n = n;
    g_view[EVENT].icon = UI_CHEATS;
    g_view[EVENT].title = "Event";
    g_view[EVENT].hint = "The game wants a town of level 15 for them.";

    static const char *const sticks[2] = { UI_LEFT_STICK, UI_RIGHT_STICK };
    row(CONTROLS, SCREEN, "Screen buttons", pad_cross_wanted() ? "D-pad" : "touch");
    row(CONTROLS, TIPS, "Control tips", settings_number("tips", 1) ? "on" : "off");
    row(CONTROLS, TO_STICKS, "Sticks", "speed, drift, swap");
    row(CONTROLS, WAYS + WAY_MAP, "Move the map", pad_way(WAY_MAP) ? sticks[stick_of(WAY_MAP)] : "none");
    row(CONTROLS, WAYS + WAY_POINTER, "Move the pointer", pad_way(WAY_POINTER) ? sticks[stick_of(WAY_POINTER)] : "none");
    row(CONTROLS, WAYS + WAY_PICK, "Pick; move a building", pad_way(WAY_PICK) ? UI_DPAD : "none");
    for (int i = 0; i < PAD_USES; i++)
        row(CONTROLS, FIXED + i, pad_use_name((PadUse)i), g_waits && g_view[CONTROLS].at == FIXED + i ? "press a button" : has((PadUse)i) ? key_of((PadUse)i) : "none");
    row(CONTROLS, FIXED + PAD_USES, "All as at first", "");
    static const uint8_t first_signs[] = { [SCREEN] = UI_TOUCH, [TIPS] = UI_TIPS, [TO_STICKS] = UI_STICKS, [WAYS + WAY_MAP] = UI_MAP, [WAYS + WAY_POINTER] = UI_POINT, [WAYS + WAY_PICK] = UI_PICK };
    static const uint8_t use_signs[PAD_USES] = { [DO_TAP] = UI_TAP, [DO_BACK] = UI_BACK, [DO_BUILD] = UI_BUILD, [DO_MOVE] = UI_MOVE, [DO_TASKS] = UI_TASKS, [DO_ZOOM_OUT] = UI_ZOOM_OUT,
                                                 [DO_ZOOM_IN] = UI_ZOOM_IN, [DO_TURN] = UI_TURN, [DO_STORE] = UI_STORE };
    for (int i = 0; i < FIXED + PAD_USES; i++) g_view[CONTROLS].row[i].game_icon = i < FIXED ? first_signs[i] : use_signs[i - FIXED];
    g_view[CONTROLS].row[FIXED + PAD_USES].game_icon = UI_USUAL;
    g_view[CONTROLS].n = FIXED + PAD_USES + 1;
    g_view[CONTROLS].icon = UI_CONTROLS;
    g_view[CONTROLS].title = "Controls";
    g_view[CONTROLS].hint = g_waits ? "The next button is the new one.  " UI_START " leaves it as it is." : g_view[CONTROLS].at <= TO_STICKS ? UI_CROSS " change     " UI_CIRCLE " back" : UI_CROSS " change     " UI_SQUARE " remove     " UI_CIRCLE " back";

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

// What this run of the app was started with. Before a town is open the event can still be changed (menu.c), the picture can't. (The size of the buttons can at any time: size.c)
static void remember_start(void) {
    static bool known;
    if (known) return;
    known = true;
    g_began.sharp = sharp_set();
    g_began.event = events_chosen();
}
void pause_town_opens(void) { remember_start(); g_began.event = events_chosen(); }
bool pause_starts_anew(void) { remember_start(); return sharp_set() != g_began.sharp; }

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

static PauseAnswer press_item(unsigned in) {
    UiView *v = &g_view[g_page];
    const bool yes = in & UI_IN_YES, sideways = in & (UI_IN_LEFT | UI_IN_RIGHT);
    if (in & (UI_IN_BACK | UI_IN_START)) {
        if (g_page != MAIN) { g_page = MAIN; return PAUSE_STAYS; }
        v->at = 0;
    } else if (!yes && !sideways) return PAUSE_STAYS;
    const int what = g_items[g_page][v->at];
    switch (what) {
    case PICTURE: turn("full-picture", sharp_set()); return PAUSE_STAYS;
    case PERFORMANCE: turn("performance", settings_number("performance", 1) != 0); return PAUSE_STAYS;
    case SIZE: size_choose((size_chosen() + (in & UI_IN_LEFT ? SIZES - 1 : 1)) % SIZES); return PAUSE_STAYS;
    case LOOK: {
        const int look = (look_set() + (in & UI_IN_LEFT ? UI_LOOKS - 1 : 1)) % UI_LOOKS;
        settings_set_number("menu-look", player_look(look) ? look : 0);
        return PAUSE_STAYS;
    }
    case FPS: turn("show-fps", settings_number("show-fps", 0) != 0); return PAUSE_STAYS;
    default: break;
    }
    if (sideways) return PAUSE_STAYS;
    switch (what) {
    case BACK: return PAUSE_GOES_ON;
    case TO_CHEATS: g_page = CHEATS; g_view[CHEATS].at = 0; return PAUSE_STAYS;
    case TO_VIDEO: g_page = VIDEO; g_view[VIDEO].at = 0; return PAUSE_STAYS;
    case TO_CONTROLS: g_page = CONTROLS; g_view[CONTROLS].at = 0; return PAUSE_STAYS;
    case WHICH_EVENT: g_page = EVENT; g_view[EVENT].at = events_chosen(); return PAUSE_STAYS;
    case GET_DONUTS: if (donuts_give(DONUTS)) g_donuts += DONUTS; return PAUSE_STAYS;
    case OTHER_TOWN: settings_set_number("ask-town", 1); return PAUSE_RESTARTS;
    case TEST: tour_start(); return PAUSE_GOES_ON;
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
    if (ui_move(v, in)) { if (g_page == STICKS || g_page == CONTROLS) fill(); return PAUSE_STAYS; }                         // (each row has its own line of help)
    PauseAnswer answer = PAUSE_STAYS;
    if (g_page < WITH_ITEMS) answer = press_item(in);
    else if (g_page == RESTART) { if (in & (UI_IN_YES | UI_IN_BACK)) answer = (in & UI_IN_YES) && v->at == 1 ? PAUSE_RESTARTS : PAUSE_GOES_ON; }
    else if (in & (UI_IN_BACK | UI_IN_START)) g_page = g_page == STICKS ? CONTROLS : g_page == EVENT ? CHEATS : MAIN;
    else if (g_page == STICKS) press_sticks(in, v->at);
    else if (g_page == CONTROLS && v->at <= TIPS) {
        if (!(in & (UI_IN_YES | UI_IN_LEFT | UI_IN_RIGHT))) return PAUSE_STAYS;
        if (v->at == SCREEN) pad_cross_want(!pad_cross_wanted()); else turn("tips", settings_number("tips", 1) != 0);
    }
    else if (in & UI_IN_YES) {
        if (g_page == EVENT) { events_choose(v->at); g_page = CHEATS; }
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
