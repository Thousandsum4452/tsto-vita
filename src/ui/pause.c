// See pause.h.
#include "pause.h"
#include "fixmenu.h"
#include "missionmenu.h"
#include "pictures.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../game/donuts.h"
#include "../game/events.h"
#include "../game/language.h"
#include "../game/missions.h"
#include "../game/options.h"
#include "../game/size.h"
#include "../game/tour.h"
#include "../server/towns.h"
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
enum { GO_ON, BACK, TO_CHEATS, TO_CONTROLS, TO_VIDEO, LOOK, OTHER_TOWN, CLOSE, GET_DONUTS, WHICH_EVENT, PICTURE, PERFORMANCE, SIZE, FPS, TEST, TO_CUSTOM, LOADING, TO_GAME, WHICH_LANGUAGE, MUSIC, EFFECTS, ASKS, FRAME_RATE, SMOOTH_MAP, SQUEEZED, FIX_MISSIONS, MISSIONS, ITEMS };
static const uint8_t g_signs[ITEMS] = { UI_GO_ON, UI_GO_ON, UI_CHEATS, UI_CONTROLS, UI_VIDEO, UI_LOOK, UI_TOWN, UI_CLOSE, UI_DONUT, UI_EVENT, UI_PICTURE, UI_GO_ON, UI_SIZE, UI_FPS, UI_GO_ON, UI_PICTURE, UI_PICTURE, UI_TIPS, UI_TIPS, UI_GO_ON, UI_GO_ON, UI_DONUT, UI_FPS, UI_FPS, UI_PICTURE, UI_GO_ON, UI_TOWN };
static bool g_before;                            // no town is open yet
typedef enum { MAIN, CHEATS, VIDEO, CUSTOM, GAME, WITH_ITEMS, EVENT = WITH_ITEMS, CONTROLS, STICKS, RESTART, LOADING_PICTURES, LANGUAGE, PAGES, MISSION_PAGES, FIX_PAGE } PageName;
enum { GAMES_OWN, RANDOM, FIRST_PICTURE };       // the rows of LOADING_PICTURES
static PictureName g_names[PICTURES_MOST];
static int g_names_n;
static uint8_t g_items[WITH_ITEMS][ITEMS];       // what is in which row
enum { SCREEN, TIPS, TO_STICKS, WAYS, FIXED = WAYS + PAD_WAYS };             // the first rows of CONTROLS: two settings, a page of its own; then sticks and D-pad, on or off
enum { SLIDERS = 4, SWAPPED = SLIDERS, STICKS_USUAL, STICK_ROWS };           // the rows of STICKS
_Static_assert((int)VOLUME_STEPS == (int)UI_STEPS, "a slider has as many steps as a volume");
static UiView g_view[PAGES];
static PageName g_page;
static struct { int event; bool sharp, squeezed; } g_began;
static int g_donuts;
static bool g_waits;                             // for the new button of the row that is picked in CONTROLS
static bool g_no_missions;                       // there is no list of them just now
static bool g_no_language;                       // one was asked for whose files aren't there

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
static bool squeezed_set(void) { return settings_number("squeezed-pictures", 0) != 0; }
static bool picture_changed(void) { return sharp_set() != g_began.sharp || squeezed_set() != g_began.squeezed; }
static bool needs_restart(void) { return picture_changed() || events_chosen() != g_began.event || language_now() != language_started(); }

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
    item(MAIN, TO_CHEATS, "Cheats", g_before ? "events" : "donuts, events, mission fix");
    item(MAIN, TO_CONTROLS, "Controls", "buttons, sticks, tips");
    item(MAIN, TO_VIDEO, "Video", "picture, speed, size");
    item(MAIN, LOOK, "Menu look", player_look_name(look_set()));
    item(MAIN, TO_GAME, "Game", "sound, language");
    if (!g_before) { item(MAIN, OTHER_TOWN, "Another town", "saves this one"); item(MAIN, CLOSE, "Save and close", ""); }
    g_view[MAIN].main = true;
    g_view[MAIN].title = g_before ? "Options" : towns_is_test() ? "Paused: town for tests" : "Paused";
    static const char *const change = UI_CROSS " change      " UI_CIRCLE " back";
    const char *const later = g_before ? (picture_changed() ? "For the picture the app starts anew when you play." : NULL) : needs_restart() ? "This comes after a restart (asked when you go on)." : NULL;
    g_view[MAIN].hint = later ? later : g_before ? UI_CROSS " choose      " UI_CIRCLE " back to my towns" : UI_CROSS " choose      " UI_CIRCLE " back to the game";

    char given[40];
    if (g_donuts) snprintf(given, sizeof given, "+ %d", g_donuts); else snprintf(given, sizeof given, "%d for free", DONUTS);
    if (!g_before) item(CHEATS, GET_DONUTS, "Get donuts", given);
    item(CHEATS, WHICH_EVENT, "Event", text);
    if (!g_before) item(CHEATS, FIX_MISSIONS, "Fix missions", missions_fix_choice() == FIX_ON ? "on" : "that are stuck");
    if (!g_before && settings_number("missions-menu", 0)) item(CHEATS, MISSIONS, "Missions", g_no_missions ? "not now" : "start any part");
    g_view[CHEATS].icon = UI_CHEATS;
    g_view[CHEATS].title = "Cheats";
    g_view[CHEATS].hint = later ? later : UI_CROSS " choose      " UI_CIRCLE " back";

    item(VIDEO, PICTURE, "Picture", sharp_set() ? "sharp" : "less work for the Vita");
    item(VIDEO, PERFORMANCE, "Performance mode", settings_number("performance", 1) ? "on" : "off");
    item(VIDEO, FRAME_RATE, "Frame rate", settings_number("steady-30", 0) ? "steady 30" : "up to 60");
    item(VIDEO, SMOOTH_MAP, "Smooth map (test)", settings_number("smooth-map", 0) ? "on" : "off");
    item(VIDEO, SQUEEZED, "Compressed pictures", squeezed_set() ? "on" : "off");
    item(VIDEO, SIZE, "The game's buttons", g_sizes[size_chosen()]);
    item(VIDEO, FPS, "Frame counter", settings_number("show-fps", 0) ? "on" : "off");
    if (!g_before) item(VIDEO, TEST, "Speed test", *tour_result() ? tour_result() : "a minute");
    item(VIDEO, TO_CUSTOM, "Customization", "loading pictures");
    g_view[VIDEO].icon = UI_VIDEO;
    g_view[VIDEO].title = "Video";
    g_view[VIDEO].hint = later ? later : change;

    static const char *const sounds[2] = { "Music", "Sound effects" };
    for (int i = SOUND_MUSIC; i <= SOUND_EFFECTS; i++) {
        snprintf(text, sizeof text, "%d%%", (options_volume(i) * 100 + VOLUME_STEPS / 2) / VOLUME_STEPS);
        g_view[GAME].row[g_view[GAME].n].slider = 1 + options_volume(i);
        item(GAME, MUSIC + i, sounds[i], text);
    }
    item(GAME, ASKS, "Confirm donut spend", options_asks() ? "on" : "off");
    item(GAME, WHICH_LANGUAGE, "Language", language_name(language_now()));
    g_view[GAME].icon = UI_TIPS;
    g_view[GAME].title = "Game";
    g_view[GAME].hint = later ? later : UI_CROSS " choose      " UI_CIRCLE " back";

    for (int i = 0; i < LANGUAGES; i++) row(LANGUAGE, i, language_name(i), i == language_now() ? "chosen" : language_there(i) ? "ready" : "not installed");
    g_view[LANGUAGE].n = LANGUAGES;
    g_view[LANGUAGE].icon = UI_TIPS;
    g_view[LANGUAGE].title = "Language";
    g_view[LANGUAGE].hint = g_no_language ? "Not installed: put its files in the dlc folder first." : UI_CROSS " choose      " UI_CIRCLE " back";

    const char *picture = pictures_chosen();
    item(CUSTOM, LOADING, "Loading pictures", !*picture ? "game's own" : !strcmp(picture, "random") ? "random" : picture);
    g_view[CUSTOM].icon = UI_PICTURE;
    g_view[CUSTOM].title = "Customization";
    g_view[CUSTOM].hint = UI_CROSS " choose      " UI_CIRCLE " back";

    UiView *p = &g_view[LOADING_PICTURES];
    row(LOADING_PICTURES, GAMES_OWN, "Game's own", !*picture ? "chosen" : "");
    row(LOADING_PICTURES, RANDOM, "Random", !strcmp(picture, "random") ? "chosen" : "");
    for (int i = 0; i < g_names_n; i++) {
        row(LOADING_PICTURES, FIRST_PICTURE + i, g_names[i], !strcmp(picture, g_names[i]) ? "chosen" : "");
        char *dot = strrchr(p->row[FIRST_PICTURE + i].text, '.');
        if (dot) *dot = 0;
    }
    p->n = FIRST_PICTURE + g_names_n;
    p->icon = UI_PICTURE;
    p->title = "Loading pictures";
    p->preview = g_page == LOADING_PICTURES && p->at >= FIRST_PICTURE ? pictures_preview(g_names[p->at - FIRST_PICTURE]) : NULL;
    p->hint = g_names_n ? "Seen from the next start of the app on." : "PNG or JPG files go into customization/loading-pictures";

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
        g_view[STICKS].row[i].steps = stick_steps((StickSetting)(i / 2));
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
    g_began.squeezed = squeezed_set();
    g_began.event = events_chosen();
}
void pause_town_opens(void) { remember_start(); g_began.event = events_chosen(); }
bool pause_starts_anew(void) { remember_start(); return picture_changed() || language_now() != language_started(); }

static void open(bool before) {
    memset(g_view, 0, sizeof g_view);
    remember_start();
    g_before = before;
    g_page = MAIN;
    g_donuts = 0;
    g_waits = false;
    g_no_language = g_no_missions = false;
    fill();
}
void pause_open(void) { open(false); }
static bool g_asking;                            // the card is all there is
static void ask(bool alone) { g_asking = alone; g_page = FIX_PAGE; fixmenu_open(alone); }
void pause_open_asking(void) { open(false); ask(true); }
void pause_owner(void) {
#ifdef OWNER_BUILD
    if (settings_number("missions-menu", -1) < 0) settings_set_number("missions-menu", 1);
#endif
    if (settings_number("missions-menu", 0)) LOGI("menu", "Cheats > Missions is switched on (missions-menu=1)");
}
void pause_open_before(void) { open(true); }
const UiView *pause_view(const char *corner) {
    if (g_page == FIX_PAGE) return fixmenu_view();
    if (g_page == MISSION_PAGES) { UiView *v = missionmenu_view(); v->corner = corner; return v; }
    g_view[g_page].corner = corner;
    return &g_view[g_page];
}

static void turn(const char *setting, int now) { settings_set_number(setting, !now); }

static PauseAnswer press_item(unsigned in) {
    UiView *v = &g_view[g_page];
    const bool yes = in & UI_IN_YES, sideways = in & (UI_IN_LEFT | UI_IN_RIGHT);
    if (in & (UI_IN_BACK | UI_IN_START)) {
        if (g_page != MAIN) { g_page = g_page == CUSTOM ? VIDEO : MAIN; return PAUSE_STAYS; }
        v->at = 0;
    } else if (!yes && !sideways) return PAUSE_STAYS;
    const int what = g_items[g_page][v->at];
    switch (what) {
    case MUSIC: case EFFECTS:
        if (sideways) options_set_volume(what - MUSIC, options_volume(what - MUSIC) + (in & UI_IN_RIGHT ? 1 : -1));
        return PAUSE_STAYS;
    case ASKS: options_set_asks(!options_asks()); return PAUSE_STAYS;
    case PICTURE: turn("full-picture", sharp_set()); return PAUSE_STAYS;
    case PERFORMANCE: turn("performance", settings_number("performance", 1) != 0); return PAUSE_STAYS;
    case FRAME_RATE: turn("steady-30", settings_number("steady-30", 0) != 0); return PAUSE_STAYS;
    case SMOOTH_MAP: turn("smooth-map", settings_number("smooth-map", 0) != 0); return PAUSE_STAYS;
    case SQUEEZED: turn("squeezed-pictures", squeezed_set()); return PAUSE_STAYS;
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
    case TO_CUSTOM: g_page = CUSTOM; g_view[CUSTOM].at = 0; return PAUSE_STAYS;
    case TO_GAME: g_page = GAME; g_view[GAME].at = 0; return PAUSE_STAYS;
    case WHICH_LANGUAGE: g_page = LANGUAGE; g_view[LANGUAGE].at = language_now(); g_no_language = false; return PAUSE_STAYS;
    case LOADING:
        g_names_n = pictures_list(g_names);
        g_page = LOADING_PICTURES;
        g_view[LOADING_PICTURES].at = 0;
        return PAUSE_STAYS;
    case MISSIONS: if (missionmenu_open()) g_page = MISSION_PAGES; else g_no_missions = true; return PAUSE_STAYS;
    case FIX_MISSIONS: ask(false); return PAUSE_STAYS;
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
    if (g_page == FIX_PAGE) {
        if (fixmenu_press(in, where) == FIXMENU_STAYS) return PAUSE_STAYS;
        if (g_asking) return PAUSE_GOES_ON;      // (its pictures are still needed while it slides away: menu.c)
        fixmenu_close();
        g_page = CHEATS;
        fill();
        return PAUSE_STAYS;
    }
    if (g_page == MISSION_PAGES) {
        const MissionAnswer a = missionmenu_press(in, where);
        if (a == MISSIONMENU_STAYS) return PAUSE_STAYS;
        missionmenu_close();
        g_page = CHEATS;
        fill();
        return a == MISSIONMENU_GOES_ON ? PAUSE_GOES_ON : PAUSE_STAYS;
    }
    UiView *v = &g_view[g_page];
    if (g_waits) { if (in || where != UI_NOTHING) { g_waits = false; fill(); } return PAUSE_STAYS; }
    if (where <= UI_SLIDER) {                    // a finger on a slider
        const int i = (UI_SLIDER - where) / UI_SLIDER_ROW;
        const int to = (UI_SLIDER - where) % UI_SLIDER_ROW;
        if (g_page == GAME && i <= SOUND_EFFECTS) options_set_volume(i, to);
        else if (g_page == STICKS && i < SLIDERS) stick_set(i % 2, (StickSetting)(i / 2), to);
        else return PAUSE_STAYS;
        v->at = i;
        fill();
        return PAUSE_STAYS;
    }
    if (where != UI_NOTHING) in |= ui_from_touch(v, where);
    if (!in) return PAUSE_STAYS;
    if (ui_move(v, in)) { g_no_language = false; if (g_page == LANGUAGE || g_page == STICKS || g_page == CONTROLS || g_page == LOADING_PICTURES) fill(); return PAUSE_STAYS; }                         // (each row has its own line of help)
    PauseAnswer answer = PAUSE_STAYS;
    if (g_page < WITH_ITEMS) answer = press_item(in);
    else if (g_page == RESTART) { if (in & (UI_IN_YES | UI_IN_BACK)) answer = (in & UI_IN_YES) && v->at == 1 ? PAUSE_RESTARTS : PAUSE_GOES_ON; }
    else if (in & (UI_IN_BACK | UI_IN_START)) g_page = g_page == LANGUAGE ? GAME : g_page == STICKS ? CONTROLS : g_page == EVENT ? CHEATS : g_page == LOADING_PICTURES ? CUSTOM : MAIN;
    else if (g_page == STICKS) press_sticks(in, v->at);
    else if (g_page == LANGUAGE) {
        if (in & UI_IN_YES) {
            g_no_language = !language_choose(v->at);
            if (!g_no_language) {
                g_page = !g_before && needs_restart() ? RESTART : GAME;
                g_view[RESTART].at = 0;
            }
        }
    }
    else if (g_page == CONTROLS && v->at <= TIPS) {
        if (!(in & (UI_IN_YES | UI_IN_LEFT | UI_IN_RIGHT))) return PAUSE_STAYS;
        if (v->at == SCREEN) pad_cross_want(!pad_cross_wanted()); else turn("tips", settings_number("tips", 1) != 0);
    }
    else if (in & UI_IN_YES) {
        if (g_page == EVENT) { events_choose(v->at); g_page = CHEATS; }
        else if (g_page == LOADING_PICTURES) { pictures_choose(v->at == GAMES_OWN ? "" : v->at == RANDOM ? "random" : g_names[v->at - FIRST_PICTURE]); g_page = CUSTOM; }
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
