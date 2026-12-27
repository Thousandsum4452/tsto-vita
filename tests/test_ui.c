// The menus (src/ui) on the PC bench: what the buttons and a finger do, and that the drawing stays in its picture. Also which button
// does what in the game (src/game/buttons.c), which the START menu changes.
// Run from the source's folder (it reads ui/ui.bin).
#include "../src/game/language.h"
#include "../src/core/settings.h"
#include "../src/platform/platform.h"
#include "../src/server/towns.h"
#include "../src/game/donuts.h"
#include "../src/game/events.h"
#include "../src/game/size.h"
#include "../src/ui/chooser.h"
#include "../src/ui/overlay.h"
#include "../src/ui/pause.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

enum { EDGE = 4096, PIXELS = UI_W * UI_H };
static uint32_t g_room[PIXELS + 2 * EDGE], g_back[PIXELS];
static uint32_t *const g_picture = g_room + EDGE;
static bool draw(const UiView *v, int lower) {   // false: it wrote outside the picture
    for (int i = 0; i < EDGE; i++) g_room[i] = g_room[PIXELS + EDGE + i] = 0x5a5a5a5a;
    player_draw(g_picture, g_back, v, lower);
    for (int i = 0; i < EDGE; i++) if (g_room[i] != 0x5a5a5a5a || g_room[PIXELS + EDGE + i] != 0x5a5a5a5a) return false;
    return true;
}
static const char *picked(void) { const UiView *v = chooser_view(""); return v->row[v->at].text; }
static bool press(unsigned in) { return chooser_press(in, UI_NOTHING); }
static bool touch(int x, int y) { return chooser_press(0, player_touched(chooser_view(""), x, y)); }

// What the START menu asks of the game
static int g_event, g_given;
static bool g_in_town = true;
int events_count(void) { return 4; }
const char *events_name(int i) { static const char *const n[] = { "by the calendar", "Christmas", "Halloween", "none" }; return n[i]; }
int events_chosen(void) { return g_event; }
void events_choose(int i) { g_event = i; }
const char *events_now(void) { return "Christmas"; }
static int g_tours;
static const char *g_lang_set;                   // the game's setting "language"
static bool g_has_italian;
static int g_volume[2] = { 5, 9 };
static bool g_asks;
int options_volume(int w) { return g_volume[w]; }
void options_set_volume(int w, int s) { g_volume[w] = s < 0 ? 0 : s > 9 ? 9 : s; }
bool options_asks(void) { return g_asks; }
void options_set_asks(bool a) { g_asks = a; }
const char *java_pref_get(const char *key) { return strcmp(key, "language") ? NULL : g_lang_set; }
void java_pref_set(const char *key, const char *v) { if (!strcmp(key, "language")) g_lang_set = v; }
bool packages_language(const char *lang) { return g_has_italian && !strcmp(lang, "it"); }
void tour_start(void) { g_tours++; }
const char *tour_result(void) { return g_tours ? "30 / 28 / 21 fps" : ""; }
bool donuts_give(int n) { if (g_in_town) g_given += n; return g_in_town; }

static const UiView *pause_now(void) { return pause_view(""); }
static PauseAnswer pause_do(unsigned in) { return pause_press(in, UI_NOTHING); }
static bool on_page(const char *row) {
    for (int i = 0; i < pause_now()->n; i++) { if (!strncmp(pause_now()->row[pause_now()->at].text, row, strlen(row))) return true; pause_do(UI_IN_DOWN); }
    return false;
}
static bool is_main(void) { return pause_now()->main; }
static bool pause_at(const char *row) {          // goes to that row, on this page or, over the main one, on another
    static const char *const pages[] = { "Cheats", "Video", "Controls" };
    if (on_page(row)) return true;
    while (!is_main() && strcmp(pause_now()->title, "Restart for it now?")) pause_do(UI_IN_BACK);
    if (on_page(row)) return true;
    for (int p = 0; p < 3 && is_main(); p++) {
        if (!on_page(pages[p])) continue;
        pause_do(UI_IN_YES);
        if (on_page(row)) return true;
        pause_do(UI_IN_BACK);
    }
    return false;
}
static const char *value(void) { return pause_now()->row[pause_now()->at].value; }

static void test_language(void) {
    g_has_italian = true;
    g_lang_set = "es";                           // set, but its files aren't there
    CHECK(languages_check() && !strcmp(g_lang_set, "en") && !language_now() && language_there(1) && !language_there(2));
    pause_open();
    CHECK(pause_at("Game") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Game") && !strcmp(value(), "56%"));
    CHECK(pause_do(UI_IN_RIGHT) == PAUSE_STAYS && g_volume[0] == 6 && pause_do(UI_IN_LEFT) == PAUSE_STAYS && g_volume[0] == 5 && pause_do(UI_IN_YES) == PAUSE_STAYS && g_volume[0] == 5);
    CHECK(pause_press(0, UI_SLIDER - UI_SLIDER_ROW - 2) == PAUSE_STAYS && g_volume[1] == 2 && !strcmp(value(), "22%"));
    CHECK(pause_at("Confirm donut") && !strcmp(value(), "off") && pause_do(UI_IN_YES) == PAUSE_STAYS && g_asks && !strcmp(value(), "on"));
    CHECK(pause_at("Language") && !strcmp(value(), "English"));
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Language") && pause_now()->n == LANGUAGES);
    CHECK(pause_at("Espanol") && !strcmp(value(), "not installed") && pause_do(UI_IN_YES) == PAUSE_STAYS && strstr(pause_now()->hint, "Not installed") && !strcmp(g_lang_set, "en"));
    CHECK(pause_do(UI_IN_UP) == PAUSE_STAYS && !strstr(pause_now()->hint, "Not installed"));
    CHECK(!strcmp(pause_now()->row[pause_now()->at].text, "Italiano") && !strcmp(value(), "ready") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(g_lang_set, "it"));
    CHECK(!strcmp(pause_now()->title, "Restart for it now?") && pause_do(UI_IN_DOWN) == PAUSE_STAYS && pause_do(UI_IN_YES) == PAUSE_RESTARTS);
    CHECK(pause_starts_anew());
    CHECK(!languages_check() && language_started() == 1 && !pause_starts_anew());
    g_lang_set = "en";
    CHECK(!languages_check());
}

static void test_pause(void) {
    pause_open();
    CHECK(!strcmp(pause_now()->title, "Paused") && !pause_now()->at && pause_do(0) == PAUSE_STAYS && pause_do(UI_IN_BACK) == PAUSE_GOES_ON && pause_do(UI_IN_START) == PAUSE_GOES_ON);
    CHECK(pause_do(UI_IN_YES) == PAUSE_GOES_ON && pause_do(UI_IN_LEFT) == PAUSE_STAYS);
    // donuts: only with a town open, and it says how many there were
    CHECK(pause_at("Get donuts") && pause_do(UI_IN_YES) == PAUSE_STAYS && pause_do(UI_IN_YES) == PAUSE_STAYS && g_given == 2000 && !strcmp(value(), "+ 2000"));
    g_in_town = false;
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && g_given == 2000 && !strcmp(value(), "+ 2000") && pause_do(UI_IN_RIGHT) == PAUSE_STAYS);
    // what can be turned, there and back: then nothing asks for a restart
    CHECK(pause_picture_size().width == 960 && size_chosen() == 2);
    CHECK(pause_at("Picture") && pause_do(UI_IN_YES) == PAUSE_STAYS && pause_picture_size().width == 720 && !settings_number("full-picture", 1) && strstr(pause_now()->hint, "restart"));
    CHECK(pause_do(UI_IN_RIGHT) == PAUSE_STAYS && pause_picture_size().width == 960 && !strstr(pause_now()->hint, "restart"));
    CHECK(pause_at("The game's buttons") && !strcmp(value(), "big") && pause_do(UI_IN_RIGHT) == PAUSE_STAYS && !strcmp(value(), "very big") && size_chosen() == 3 && !strstr(pause_now()->hint, "restart"));
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(value(), "huge") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(value(), "normal") && size_chosen() == 0);
    CHECK(pause_do(UI_IN_LEFT) == PAUSE_STAYS && pause_do(UI_IN_LEFT) == PAUSE_STAYS && pause_do(UI_IN_LEFT) == PAUSE_STAYS && !strcmp(value(), "big") && SIZES >= 4);
    CHECK(pause_at("Control tips") && !strcmp(value(), "on") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(value(), "off") && pause_do(UI_IN_YES) == PAUSE_STAYS && settings_number("tips", 0));
    CHECK(pause_at("Performance mode") && !strcmp(value(), "on") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(value(), "off") && !settings_number("performance", 1));
    CHECK(pause_do(UI_IN_LEFT) == PAUSE_STAYS && settings_number("performance", 0) == 1 && !strstr(pause_now()->hint, "restart"));
    CHECK(pause_at("Frame counter") && pause_do(UI_IN_YES) == PAUSE_STAYS && settings_number("show-fps", 0) == 1 && !strcmp(pause_now()->title, "Video") && pause_do(UI_IN_BACK) == PAUSE_STAYS && is_main() && pause_do(UI_IN_BACK) == PAUSE_GOES_ON);
    // an event: it comes with a restart, which is asked for
    pause_open();
    CHECK(pause_at("Event") && !strcmp(value(), "by the calendar, Christmas") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Event") && !pause_now()->at && pause_now()->n == 4);
    CHECK(pause_do(UI_IN_DOWN) == PAUSE_STAYS && pause_do(UI_IN_BACK) == PAUSE_STAYS && !g_event && !strcmp(pause_now()->title, "Cheats") && !strcmp(pause_now()->row[pause_now()->at].text, "Event"));
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && pause_at("Halloween") && pause_do(UI_IN_YES) == PAUSE_STAYS && g_event == 2 && pause_at("Event") && !strcmp(value(), "Halloween"));
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && is_main() && pause_do(UI_IN_BACK) == PAUSE_STAYS && !strcmp(pause_now()->title, "Restart for it now?") && pause_do(UI_IN_YES) == PAUSE_GOES_ON);
    pause_open();                                                            // "later": the next time it is asked again
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && pause_do(UI_IN_DOWN) == PAUSE_STAYS && pause_do(UI_IN_YES) == PAUSE_RESTARTS);
    pause_open();
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && pause_do(UI_IN_BACK) == PAUSE_GOES_ON);
    g_event = 0;
    // another button for something
    pause_open();
    CHECK(pause_at("Controls") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Controls") && !strcmp(pause_now()->row[pause_now()->at].text, "Screen buttons") && pause_at("Tap, OK"));
    CHECK(!pause_wants_button() && pause_do(UI_IN_YES) == PAUSE_STAYS && pause_wants_button() && !strcmp(value(), "press a button"));
    pause_button(PAD_TRIANGLE);
    CHECK(!pause_wants_button() && pad_button(DO_TAP) == PAD_TRIANGLE && !strcmp(value(), UI_TRIANGLE) && !strcmp(settings_get("button-tap", ""), "triangle"));
    pause_do(UI_IN_YES);
    pause_button(PAD_START);
    CHECK(!pause_wants_button() && pad_button(DO_TAP) == PAD_TRIANGLE);      // START stays the menu's
    pause_do(UI_IN_YES);
    pause_button(PAD_UP);
    CHECK(!pause_wants_button() && pad_button(DO_TAP) == PAD_TRIANGLE);      // and the D-pad what it is
    pause_do(UI_IN_YES);
    CHECK(pause_press(0, 0) == PAUSE_STAYS && !pause_wants_button());        // a finger: never mind
    pause_do(UI_IN_UP);
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && !pause_wants_button());      // "Pick; move a building": always the D-pad
    // square takes one away, cross brings it back
    CHECK(pause_at("Move the pointer") && pause_do(UI_IN_NEW) == PAUSE_STAYS && !pad_way(WAY_POINTER) && !strcmp(value(), "none") && !settings_number("stick-pointer", 1) && pad_way(WAY_MAP));
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && pad_way(WAY_POINTER) && !strcmp(value(), UI_RIGHT_STICK) && pause_do(UI_IN_NEW) == PAUSE_STAYS && !pad_way(WAY_POINTER));
    CHECK(pause_at("Tasks") && pause_do(UI_IN_NEW) == PAUSE_STAYS && pad_button(DO_TASKS) == PAD_NONE && !strcmp(value(), "none") && !strcmp(settings_get("button-tasks", ""), "none"));
    CHECK(pause_do(UI_IN_YES) == PAUSE_STAYS && pause_wants_button());
    pause_button(PAD_SELECT);
    CHECK(pad_button(DO_TASKS) == PAD_SELECT && !strcmp(value(), UI_SELECT));
    CHECK(pause_at("All as at first") && pause_do(UI_IN_NEW) == PAUSE_STAYS && !pad_way(WAY_POINTER));
    CHECK(pause_at("All as at first") && pause_do(UI_IN_YES) == PAUSE_STAYS && pad_button(DO_TAP) == PAD_CROSS && !strcmp(settings_get("button-tap", ""), "cross"));
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && !strcmp(pause_now()->title, "Paused"));
    CHECK(pause_at("Another town") && pause_do(UI_IN_YES) == PAUSE_RESTARTS && settings_number("ask-town", 0) == 1);
    CHECK(pause_at("Save and close") && pause_do(UI_IN_YES) == PAUSE_CLOSES);
    // the sticks: sliders, with the buttons and with a finger, and the swap
    pause_open();
    CHECK(pause_at("Controls") && pause_do(UI_IN_YES) == PAUSE_STAYS && pause_at("Sticks") && pause_do(UI_IN_NEW) == PAUSE_STAYS && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Sticks"));
    CHECK(!strcmp(value(), "100%") && pause_do(UI_IN_RIGHT) == PAUSE_STAYS && !strcmp(value(), "105%") && settings_number("stick-left-speed-5", 0) == 17 && pause_do(UI_IN_LEFT) == PAUSE_STAYS && pause_do(UI_IN_LEFT) == PAUSE_STAYS && !strcmp(value(), "95%") && stick_percent(1, STICK_SPEED) == 100);
    for (int i = 0; i < 40; i++) pause_do(UI_IN_LEFT);
    CHECK(!strcmp(value(), "20%") && pause_now()->row[0].slider == 1);
    draw(pause_now(), 0);
    int hits = 0;
    uint64_t found = 0;
    for (int x = 162; x < 639; x++) {            // the finger finds every step of the second one, from left to right
        const int hit = player_touched(pause_now(), x, 284);
        if (hit <= UI_SLIDER) { pause_press(0, hit); hits += pause_now()->at == 1 && stick_step(1, STICK_SPEED) == (UI_SLIDER - hit) % UI_SLIDER_ROW && (UI_SLIDER - hit) / UI_SLIDER_ROW == 1; found |= 1ull << (UI_SLIDER - hit) % UI_SLIDER_ROW; }
        else CHECK(hit == 1);
    }
    CHECK(hits > 130 && hits < 180 && found == (1ull << 37) - 1 && stick_step(1, STICK_SPEED) == stick_steps(STICK_SPEED) && !strcmp(value(), "200%"));
    float a = 0.5f, b = 0, c = 0.15f, d = -1;
    sticks_read(&a, &b, &c, &d);
    CHECK(a == 0.5f && !b && !c && d == -1 && stick_push(WAY_POINTER, d) < -1.99f && stick_push(WAY_MAP, a) > 0 && stick_push(WAY_MAP, a) < 0.1f && !stick_push(WAY_MAP, 0.18f));
    pause_do(UI_IN_DOWN); pause_do(UI_IN_DOWN);
    CHECK(!strcmp(pause_now()->row[pause_now()->at].text, UI_RIGHT_STICK " drift guard") && !strcmp(value(), "18%"));
    for (int i = 0; i < 9; i++) pause_do(UI_IN_RIGHT);
    CHECK(!strcmp(value(), "60%") && pause_do(UI_IN_DOWN) == PAUSE_STAYS && !strcmp(value(), "no") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(value(), "yes") && sticks_swapped());
    a = 1; b = 0; c = 0.5f; d = -1;              // swapped: the right one, which now ignores a lot, moves the map
    sticks_read(&a, &b, &c, &d);
    CHECK(!a && b == -1 && c == 1 && !d && stick_push(WAY_MAP, b) < -1.99f && stick_push(WAY_POINTER, c) < 0.21f && strstr(pause_tip(1), UI_RIGHT_STICK));
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && !strcmp(pause_now()->title, "Controls") && pause_at("Move the map") && !strcmp(value(), UI_RIGHT_STICK) && pause_at("Sticks") && pause_do(UI_IN_YES) == PAUSE_STAYS);
    CHECK(pause_at("All as at first") && pause_do(UI_IN_YES) == PAUSE_STAYS && !sticks_swapped() && stick_percent(0, STICK_SPEED) == 100 && stick_percent(1, STICK_DEAD) == 18);
    // a finger on each row that can be seen does what the button does
    pause_open();
    CHECK(pause_press(0, player_touched(pause_now(), 200, 230)) == PAUSE_GOES_ON);
    CHECK(pause_press(0, player_touched(pause_now(), 200, 290)) == PAUSE_STAYS && !strcmp(pause_now()->title, "Cheats"));
    CHECK(pause_press(0, player_touched(pause_now(), 200, 290)) == PAUSE_STAYS && !strcmp(pause_now()->title, "Event"));
    // everything of it is drawn inside the picture
    bool all = true;
    pause_open();
    for (int page = 0; page < 6; page++) {
        const char *const rows[] = { "", "Event", "Controls", "Sticks", "Cheats", "Video" };
        if (page) CHECK(pause_at(rows[page]) && pause_do(UI_IN_YES) == PAUSE_STAYS);
        for (int i = 0; i < pause_now()->n; i++) { all = all && draw(pause_now(), 0); pause_do(UI_IN_DOWN); }
    }
    CHECK(all);
    // the tips on the loading screen fit on it, whatever the buttons are
    int widest = 0;
    for (int b = PAD_CROSS; b < PAD_START; b++) {
        for (int u = 0; u < PAD_USES; u++) pad_choose((PadUse)u, (PadButton)(PAD_CROSS + (b + u) % (PAD_START - PAD_CROSS)));
        for (unsigned n = 0; n < 7; n++) { const int w = draw_width(SMALL_TEXT, pause_tip(n)); if (w > widest) widest = w; }
    }
    for (int u = 0; u < PAD_USES; u++) pad_choose_none((PadUse)u);           // and there is always one, whatever is taken away
    for (int w = 0; w < PAD_WAYS; w++) pad_way_set((PadWay)w, false);
    for (unsigned n = 0; n < 7; n++) all = all && strstr(pause_tip(n), "opens the menu");
    CHECK(all);
    pad_choose_usual();
    CHECK(pad_way(WAY_POINTER) && pad_way(WAY_MAP) && pad_way(WAY_PICK));
    CHECK(widest > 200 && widest < 560);
}

static bool no_clash(void) {                     // no button does two things at once
    for (int a = 0; a < PAD_USES; a++) for (int b = 0; b < a; b++)
        if (pad_button((PadUse)a) != PAD_NONE && (pad_use_places((PadUse)a) & pad_use_places((PadUse)b)) && pad_button((PadUse)a) == pad_button((PadUse)b)) return false;
    return true;
}
// LOOKS=folder keeps some of the pictures, to be looked at
static void keep(int look, int page) {
    if (!getenv("LOOKS")) return;
    char name[80];
    snprintf(name, sizeof name, "%s/look-%d-%d.rgba", getenv("LOOKS"), look, page);
    FILE *f = fopen(name, "wb");
    if (f) { fwrite(g_picture, 4, PIXELS, f); fclose(f); }
}
// Every look, with every page, up and down on the screen: nothing outside the picture, and a finger finds what is drawn
static void test_looks(void) {
    settings_set_number("menu-look", 0);
    pause_open();
    CHECK(pause_at("Menu look") && !strcmp(value(), "Player"));
    for (int look = 1; look <= UI_LOOKS; look++) {
        const int now = look % UI_LOOKS;
        CHECK(pause_at("Menu look") && pause_do(UI_IN_YES) == PAUSE_STAYS && settings_number("menu-look", 9) == now && !strcmp(value(), player_look_name(now)));
        bool all = true;
        static const char *const rows[] = { "", "Event", "Controls", "Sticks", "Cheats", "Video" };
        for (int page = 0; page < 6; page++) {
            while (!is_main()) pause_do(UI_IN_BACK);
            if (page) { pause_at(rows[page]); pause_do(UI_IN_YES); }
            for (int i = 0; i < pause_now()->n; i++) {
                for (int lower = -26; lower <= 560; lower += 73) all = all && draw(pause_now(), lower);
                do all = all && draw(pause_now(), 0); while (player_moves());
                pause_do(UI_IN_DOWN);
            }
            const bool flows = now == 2 && pause_now()->row[0].icon;
            const int x = flows ? 379 : 300, was = pause_now()->at, hit = player_touched(pause_now(), x, now == 0 ? 330 : 250);
            all = all && (hit >= 0 ? hit < pause_now()->n : flows ? hit == UI_OK : pause_now()->n < 5) && pause_now()->at == was;           // (a short page has nothing there)
            if (getenv("LOOKS")) {
                pause_do(UI_IN_DOWN);
                do draw(pause_now(), 0); while (player_moves());
                keep(now, page < 4 ? page : page + 2);
            }
        }
        while (!is_main()) pause_do(UI_IN_BACK);
        for (unsigned t = 0; t < 40; t++) all = all && draw(loading_view(1000 + t * 900, "A town with a very long name in deed 12"), t == 39 ? 0 : (int)t * 9 - 20);
        keep(now, 5);
        chooser_open();
        all = all && draw(chooser_view("12:00   84%"), 0);
        keep(now, 4);
        CHECK(all);
    }
    player_files("ui/not-there/");
    CHECK(!player_look(2) && draw(pause_now(), 0) && !player_look(1) && player_look(0) && draw(pause_now(), 0));
    player_files("ui/");
}
// Signs out of the game, made here: those that are there are shown, where one is missing the drawn one is, and a file that isn't whole counts for nothing
static uint32_t what_is_shown(void) { uint32_t s = 1; for (int i = 0; i < PIXELS; i++) s = (s ^ g_picture[i]) * 16777619u; return s; }
static void test_tiles(void) {
    char file[300];
    snprintf(file, sizeof file, "%s/tiles.bin", plat_data_dir());
    UiTiles t = { .magic = UI_TILES_MAGIC, .n = UI_GAME_ICONS - 1 };
    t.there[UI_GO_ON - 1] = t.there[UI_TAP - 1] = 1;
    static uint32_t point[UI_TILE_W * UI_TILE_H];
    for (int i = 0; i < UI_TILE_W * UI_TILE_H; i++) point[i] = 0xff30c0f0u;
    FILE *f = fopen(file, "wb");
    CHECK(f && fwrite(&t, sizeof t, 1, f) == 1);
    for (int i = 1; i < UI_GAME_ICONS; i++) CHECK(fwrite(point, sizeof point, 1, f) == 1);
    const long whole = ftell(f);
    fclose(f);
    pause_open();
    CHECK(player_look(0) && draw(pause_now(), 0));
    const uint32_t drawn = what_is_shown();
    player_icons(file);
    CHECK(player_look(0) && draw(pause_now(), 0) && what_is_shown() != drawn);
    int yellow = 0;
    for (int i = 0; i < PIXELS; i++) yellow += g_picture[i] == 0xff30c0f0u;
    CHECK(yellow == UI_TILE_W * UI_TILE_H);      // (one of the rows that are shown has one)
    CHECK(pause_at("Tap, OK") && draw(pause_now(), 0) && pause_do(UI_IN_BACK) == PAUSE_STAYS);
    CHECK(player_look(1) && draw(pause_now(), 0) && player_look(0));
    CHECK(!truncate(file, whole - 1) && player_look(0) && draw(pause_now(), 0));
    yellow = 0;
    for (int i = 0; i < PIXELS; i++) yellow += g_picture[i] == 0xff30c0f0u;
    CHECK(!yellow);
    player_icons("");
    CHECK(player_look(-1) || player_look(0));
}
// The same menu before the game begins: without what needs a town. The size and the event count at once, the picture needs a new start
static void test_before(void) {
    pause_open();
    CHECK(pause_at("Get donuts") && pause_at("Another town") && !pause_starts_anew());
    pause_open_before();
    CHECK(!pause_at("Get donuts") && !pause_at("Another town") && !pause_at("Save and close") && !strcmp(pause_now()->title, "Options"));
    CHECK(pause_at("Screen buttons") && !strcmp(value(), "D-pad") && pause_do(UI_IN_YES) == PAUSE_STAYS && !pad_cross_wanted() && !strcmp(value(), "touch"));
    CHECK(pause_do(UI_IN_LEFT) == PAUSE_STAYS && pad_cross_wanted());
    CHECK(pause_at("The game's buttons") && pause_do(UI_IN_YES) == PAUSE_STAYS && !pause_starts_anew());
    CHECK(pause_at("Event") && pause_do(UI_IN_YES) == PAUSE_STAYS && !strcmp(pause_now()->title, "Event") && pause_do(UI_IN_DOWN) == PAUSE_STAYS && pause_do(UI_IN_YES) == PAUSE_STAYS);
    CHECK(!pause_starts_anew() && pause_at("Back to my towns") && pause_do(UI_IN_YES) == PAUSE_GOES_ON);
    pause_town_opens();
    pause_open();                                // in that town there is nothing left to be asked
    CHECK(pause_do(UI_IN_BACK) == PAUSE_GOES_ON);
    pause_open_before();
    CHECK(pause_at("Picture") && pause_do(UI_IN_YES) == PAUSE_STAYS && pause_starts_anew() && pause_do(UI_IN_YES) == PAUSE_STAYS && !pause_starts_anew());
    CHECK(pause_do(UI_IN_BACK) == PAUSE_STAYS && pause_do(UI_IN_BACK) == PAUSE_GOES_ON);
    events_choose(0);
    pause_town_opens();
}
static void test_buttons(void) {
    CHECK(no_clash() && pad_button(DO_BACK) == PAD_CIRCLE && pad_button(DO_TURN) == PAD_SQUARE && pad_button(DO_MOVE) == PAD_SQUARE);       // (never at the same time)
    pad_choose(DO_TAP, PAD_CIRCLE);              // they change places
    CHECK(pad_button(DO_TAP) == PAD_CIRCLE && pad_button(DO_BACK) == PAD_CROSS && no_clash());
    unsigned seed = 3;
    bool all = true;
    for (int i = 0; i < 20000 && all; i++) {
        const PadUse u = (PadUse)(rand_r(&seed) % PAD_USES);
        const PadButton b = (PadButton)(PAD_CROSS + rand_r(&seed) % (PAD_START - PAD_CROSS));
        int none = 0, still = 0;
        if (i % 5 == 4) pad_choose_none((PadUse)(rand_r(&seed) % PAD_USES));
        for (int o = 0; o < PAD_USES; o++) none += o != (int)u && pad_button((PadUse)o) == PAD_NONE;
        pad_choose(u, b);
        all = pad_button(u) == b && no_clash();
        for (int o = 0; o < PAD_USES; o++) { all = all && pad_button((PadUse)o) >= PAD_CROSS && pad_button((PadUse)o) != PAD_START; still += pad_button((PadUse)o) == PAD_NONE; }
        all = all && still == none;              // choosing one takes nothing away from another
        if (!all) printf("after %d: %s on %d\n", i, pad_use_name(u), b);
    }
    CHECK(all);
    pad_choose(DO_TAP, PAD_START);
    pad_choose(DO_TAP, PAD_LEFT);
    CHECK(pad_button(DO_TAP) != PAD_START && pad_button(DO_TAP) != PAD_LEFT);
    pad_choose_usual();
    CHECK(no_clash() && pad_button(DO_TAP) == PAD_CROSS);
}

// The pointer, the frame and the tips over the game's picture: never outside it, wherever they are
static void test_overlay(void) {
    enum { STRIDE = 1024, W = 960, H = 544, ALL = STRIDE * H };
    static uint32_t room[ALL + 2 * EDGE];
    uint32_t *const picture = room + EDGE;
    static uint32_t money[45 * 31];
    for (int k = 0; k < 45 * 31; k++) money[k] = 0x80402010u;
    overlay_money(money, 45, 31);
    unsigned seed = 9;
    bool all = true, seen = false;
    for (int i = 0; i < 3000 && all; i++) {
        PadView v = { .what = i % 3, .x = (int)(rand_r(&seed) % 1000) - 200, .y = (int)(rand_r(&seed) % 700) - 200, .w = (int)(rand_r(&seed) % 500), .h = (int)(rand_r(&seed) % 300) };
        v.tip_count = i % 6;
        v.cross = i % 4 == 1;                    // (half of it outside now and then, and of any size)
        v.collecting = i % 8 == 1;
        v.cross_x = (int)(rand_r(&seed) % 800) - 100;
        v.cross_y = (int)(rand_r(&seed) % 500) - 100;
        v.cross_size = 52 + (i % 100 == 1 ? (int)(rand_r(&seed) % 60) : 0);
        v.cross_step = v.cross_size + 4;
        for (int k = 0; k < 2; k++) { v.sign[k].on = i % 3 == k; v.sign[k].button = (PadButton)(rand_r(&seed) % (PAD_BUTTONS + 1)); v.sign[k].x = (int)(rand_r(&seed) % 800) - 50; v.sign[k].y = (int)(rand_r(&seed) % 500) - 50; }
        for (int k = 0; k < v.tip_count; k++) v.tips[k] = (PadTip){ (PadButton)(rand_r(&seed) % PAD_BUTTONS), i % 2 ? "Put down" : "a text that is much longer than any of them is" };
        if (i % 50 == 0) for (int k = 0; k < ALL + 2 * EDGE; k++) room[k] = 0x5a5a5a5a;
        overlay_show(&v, 640, 368, i % 5);
        overlay_draw(picture, STRIDE, W, H);
        for (int k = 0; k < EDGE; k++) all = all && room[k] == 0x5a5a5a5a && room[ALL + EDGE + k] == 0x5a5a5a5a;
        for (int y = 0; y < H; y++) for (int x = W; x < STRIDE; x += 7) all = all && picture[y * STRIDE + x] == 0x5a5a5a5a;
        seen = seen || picture[10 * STRIDE + W / 2] != 0x5a5a5a5a;
    }
    CHECK(all && seen);
    for (int k = 0; k < ALL; k++) picture[k] = 0;
    overlay_show(&(PadView){ .what = VIEW_NOTHING }, 640, 368, true);
    overlay_draw(picture, STRIDE, W, H);
    for (int k = 0; k < ALL; k++) all = all && !picture[k];
    CHECK(all);
}

// The layer that slides in shows what drawing the whole player shows
static void test_slide(void) {
    static uint32_t layer[UI_W * UI_LAYER_H], spare[UI_W * UI_LAYER_H], out[PIXELS];
    static const int at[] = { 0, -26, -3, 1, 40, 200, 500, UI_H, UI_H + 26 };
    for (int i = 0; i < PIXELS; i++) g_back[i] = 0xff000000u | (uint32_t)(i * 2654435761u >> 8);
    for (int look = 0; look < UI_LOOKS; look++) {
        CHECK(player_look(look));
        pause_open();
        const UiView *v = pause_view("12:00   50%");
        player_layer(layer, spare, v);
        for (unsigned n = 0; n < sizeof at / sizeof *at; n++) {
            player_slide(out, g_back, layer, at[n]);
            CHECK(draw(v, at[n]));
            int most = 0, far = 0;
            for (int i = 0; i < PIXELS; i++)
                for (int s = 0; s < 24; s += 8) {
                    const int d = abs((int)(out[i] >> s & 255) - (int)(g_picture[i] >> s & 255));
                    if (d > most) most = d;
                    far += d > 2;
                }
            if (most > 2) printf("look %d at %d: %d levels off, %d values by more than 2\n", look, at[n], most, far);
            CHECK(most <= 3);
        }
    }
    player_look(0);
}

int main(void) {
    // a speed from up to 0.5.2, in steps of 20 %, stays as fast
    settings_set_number("stick-right-speed", 6);
    CHECK(stick_percent(1, STICK_SPEED) == 140 && stick_percent(0, STICK_SPEED) == 100 && stick_percent(1, STICK_DEAD) == 18);
    stick_set(1, STICK_SPEED, 16);
    CHECK(stick_percent(1, STICK_SPEED) == 100 && settings_number("stick-right-speed-5", 0) == 16);
    player_files("ui/");
    CHECK(draw_load("ui/ui.bin"));
    CHECK(!draw_load("ui/not-there.bin") && draw_load("ui/ui.bin"));
    for (int i = 0; i < PIXELS; i++) g_back[i] = 0xff204060;

    // the towns: the first start has made one; the last row makes another
    chooser_open();
    const UiView *v = chooser_view("12:34");
    CHECK(v->n == 3 && !strcmp(picked(), "Town 1") && !strcmp(v->row[1].text, "+ New town") && !strcmp(v->row[2].text, "Options") && !strcmp(v->corner, "opens by itself") && chooser_untouched());
    CHECK(!press(0) && chooser_untouched());
    CHECK(!chooser_wants_options() && !press(UI_IN_UP) && !press(UI_IN_YES) && chooser_wants_options() && !chooser_wants_options());
    CHECK(!press(UI_IN_UP) && !strcmp(picked(), "+ New town") && !chooser_untouched() && !strcmp(chooser_view("12:34")->corner, "12:34"));
    CHECK(!press(UI_IN_DOWN) && !press(UI_IN_DOWN) && !strcmp(picked(), "Town 1"));
    CHECK(!press(UI_IN_NEW) && !strcmp(picked(), "Town 2") && chooser_view("")->n == 4);
    CHECK(!press(UI_IN_COPY) && !strcmp(picked(), "Town 2 copy") && chooser_view("")->n == 5);
    // delete: it asks, and "no" comes first
    CHECK(!press(UI_IN_DELETE) && !strcmp(chooser_view("")->title, "Delete \"Town 2 copy\"?") && !strcmp(picked(), "No, keep it"));
    CHECK(!press(UI_IN_YES) && chooser_view("")->n == 5);
    CHECK(!press(UI_IN_DELETE) && !press(UI_IN_DOWN) && !press(UI_IN_BACK) && chooser_view("")->n == 5 && !strcmp(picked(), "Town 2 copy"));
    CHECK(!press(UI_IN_DELETE) && !press(UI_IN_DOWN) && !press(UI_IN_YES) && chooser_view("")->n == 4);
    // copying or deleting the row for a new town does nothing
    while (strcmp(picked(), "+ New town")) press(UI_IN_DOWN);
    CHECK(!press(UI_IN_COPY) && !press(UI_IN_DELETE) && chooser_view("")->n == 4 && !strcmp(picked(), "+ New town"));

    // a finger: the keys below the list, the knob, a row (which opens that town)
    v = chooser_view("");
    CHECK(player_touched(v, 124 + 614, 305) == UI_OK && player_touched(v, 124 + 614, 250) == UI_UP && player_touched(v, 124 + 614, 360) == UI_DOWN);
    CHECK(player_touched(v, 10, 10) == UI_NOTHING && player_touched(v, 200, 190) == UI_NOTHING && player_touched(v, 300, 460) == UI_NOTHING);
    CHECK(player_touched(v, 200, 230) == 0 && player_touched(v, 600, 290) == 1 && player_touched(v, 200, 480) == UI_KEY && player_touched(v, 380, 480) == UI_KEY - 1);
    CHECK(!touch(200, 480) && !strcmp(picked(), "Town 3"));
    CHECK(!touch(124 + 614, 360) && strcmp(picked(), "Town 3"));
    towns_ask();
    char want[48];
    snprintf(want, sizeof want, "%s", chooser_view("")->row[1].text);
    CHECK(!towns_decided() && touch(200, 290) && towns_decided() && !strcmp(towns_chosen(), want));
    // the row for a new town makes one and opens it
    chooser_open();
    CHECK(!strcmp(picked(), want));
    while (strcmp(picked(), "+ New town")) press(UI_IN_DOWN);
    CHECK(press(UI_IN_YES) && !strcmp(towns_chosen(), "Town 4"));

    // many towns: the picked one is always among those shown, and a finger finds it there
    char name[48];
    for (int i = 0; i < 45; i++) towns_new(name, sizeof name);
    chooser_open();
    bool all = true;
    for (int i = 0; i < 90; i++) {
        press(UI_IN_DOWN);
        v = chooser_view("");
        bool seen = false;
        for (int y = 225; y < 460; y += 10) if (player_touched(v, 200, y) == v->at) seen = true;
        all = all && seen && v->n <= UI_ROWS && draw(v, 0);
    }
    CHECK(all);

    // drawing: inside its picture wherever it slides, with texts of any length, letters that aren't there, and nothing at all
    static UiView w;
    CHECK(draw(&w, 0));
    w.title = "A title that is far too long for the little screen of this player, isn't it?";
    w.corner = "and this one too";
    w.n = 3;
    for (int i = 0; i < 3; i++) { memset(w.row[i].text, 'W', 39); memset(w.row[i].value, "@\xff\x01"[i], 39); }
    w.hint = w.title;
    CHECK(draw(&w, 0) && draw(&w, 1) && draw(&w, 300) && draw(&w, UI_H - 1) && draw(&w, UI_H + 50));
    CHECK(!memcmp(g_picture, g_back, sizeof g_back));                        // (all the way down: only what is behind it)
    w.n = 0;
    w.name = w.below = w.title;
    for (w.done = -1; w.done < 2; w.done += 0.25f) { w.moment += 977; if (!draw(&w, 7)) all = false; }
    CHECK(all);

    // the loading: it only goes forward, and what it took is known the next time
    settings_set("loading-1", "");
    settings_set("loading-2", "");
    loading_start(1000);
    float before = -1;
    for (uint64_t t = 1000; t < 900000; t += 5000) {
        if (t == 61000) { CHECK(before > 0.2f && before < 0.5f); towns_wait(); }       // the game asks for its town
        const UiView *l = loading_view(t, "Town 1");
        if (l->done < before - 0.001f || l->done > 1) all = false;
        before = l->done;
    }
    CHECK(all && before > 0.9f);
    CHECK(settings_number("loading-1", 0) == 60000);      // the game asked at 61 s, though the town had been chosen before
    loading_done(200000);
    CHECK(settings_number("loading-2", 0) == 139000);

    // a picture of another size fills ours, corner to corner
    static uint32_t small[7 * 4];
    for (int i = 0; i < 28; i++) small[i] = 0xff000000u;
    small[0] = 0xff0000ffu;
    small[3 * 7 + 5] = 0xffff0000u;              // (7 in a row, 6 of them the picture)
    picture_fit(g_picture, small, 7, 6, 4);
    CHECK(g_picture[0] == 0xff0000ffu && g_picture[PIXELS - 1] == 0xffff0000u && g_picture[UI_W * 200 + 480] == 0xff000000u);
    test_buttons();
    test_language();
    test_pause();
    test_looks();
    test_tiles();
    test_before();
    test_overlay();
    test_slide();
    draw_unload();
    printf("ui tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
