// See chooser.h.
#include "chooser.h"
#include "pause.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include "../server/towns.h"
#include <stdio.h>
#include <string.h>
#include <time.h>

unsigned ui_from_touch(UiView *v, int where) {
    static const unsigned keys[UI_KEYS] = { UI_IN_NEW, UI_IN_COPY, UI_IN_DELETE };
    if (where == UI_UP) return UI_IN_UP;
    if (where == UI_DOWN) return UI_IN_DOWN;
    if (where == UI_OK) return UI_IN_YES;
    if (where <= UI_SLIDER) return 0;            // (pause.c)
    if (where <= UI_KEY) return keys[UI_KEY - where];
    if (where < 0 || where >= v->n) return 0;
    v->at = where;
    return UI_IN_YES;
}
bool ui_move(UiView *v, unsigned in) {
    if (!v->n || !(in & (UI_IN_UP | UI_IN_DOWN))) return false;
    v->at = (v->at + (in & UI_IN_UP ? v->n - 1 : 1)) % v->n;
    return true;
}

// ---- which town? -------------------------------------------------------------------------------------------------------
static Town g_towns[UI_ROWS - 2];
static int g_ntowns;
static UiView g_list, g_sure;                    // the towns; "delete it?"
static char g_title[80];
static bool g_asking, g_untouched, g_options;

static void say(UiView *v, int i, const char *text, const char *value) {
    snprintf(v->row[i].text, sizeof v->row[i].text, "%s", text);
    snprintf(v->row[i].value, sizeof v->row[i].value, "%s", value);
}

static void read_towns(const char *pick) {
    g_ntowns = towns_list(g_towns, UI_ROWS - 2);
    g_list.at = 0;
    for (int i = 0; i < g_ntowns; i++) {
        const Town *t = &g_towns[i];
        char value[40] = "new", when[16] = "";
        if (t->started) {
            time_t at = (time_t)(t->saved_at + plat_utc_offset_s());
            struct tm tm;
            if (gmtime_r(&at, &tm)) strftime(when, sizeof when, "%d %b %H:%M", &tm);
            snprintf(value, sizeof value, "level %u   %s", t->level, when);
        }
        say(&g_list, i, t->name, value);
        if (!strcmp(t->name, pick)) g_list.at = i;
    }
    say(&g_list, g_ntowns, "+ New town", "");
    say(&g_list, g_ntowns + 1, "Options", "buttons, picture, event");
    g_list.n = g_ntowns + 2;
}

void chooser_open(void) {
    memset(&g_list, 0, sizeof g_list);
    g_list.title = "My towns";
    g_list.key[0] = UI_SQUARE " New";
    g_list.key[1] = UI_TRIANGLE " Copy";
    g_list.key[2] = UI_SELECT " Delete";
    memset(&g_sure, 0, sizeof g_sure);
    g_sure.title = g_title;
    g_sure.n = 2;
    say(&g_sure, 0, "No, keep it", "");
    say(&g_sure, 1, "Yes, delete it for good", "");
    g_asking = false;
    g_untouched = true;
    read_towns(towns_chosen());
}

const UiView *chooser_view(const char *corner) {
    g_list.corner = g_untouched ? "opens by itself" : corner;
    return g_asking ? &g_sure : &g_list;
}
bool chooser_wants_options(void) { const bool w = g_options; g_options = false; return w; }
bool chooser_untouched(void) { return g_untouched; }
void chooser_take(void) {
    char name[48];
    if (g_list.at > g_ntowns) snprintf(name, sizeof name, "%s", towns_chosen());
    else if (g_list.at < g_ntowns) snprintf(name, sizeof name, "%s", g_towns[g_list.at].name);
    else if (!towns_new(name, sizeof name)) snprintf(name, sizeof name, "%s", towns_chosen());
    LOGI("town", "playing %s", name);
    towns_choose(name);
}

bool chooser_press(unsigned in, int where) {
    UiView *v = g_asking ? &g_sure : &g_list;
    if (where != UI_NOTHING) in |= ui_from_touch(v, where);
    if (!in) return false;
    g_untouched = false;
    if (ui_move(v, in)) return false;
    char name[48];
    const char *picked = g_list.at < g_ntowns ? g_towns[g_list.at].name : NULL;
    if (g_asking) {
        if (!(in & (UI_IN_YES | UI_IN_BACK))) return false;
        g_asking = false;
        if ((in & UI_IN_YES) && g_sure.at == 1 && picked) { LOGI("town", "%s deleted", picked); towns_delete(picked); read_towns(""); }
    } else if (in & UI_IN_NEW) {
        if (towns_new(name, sizeof name)) read_towns(name);
    } else if ((in & UI_IN_COPY) && picked) {
        if (towns_copy(picked, name, sizeof name)) read_towns(name);
    } else if ((in & UI_IN_DELETE) && picked) {
        snprintf(g_title, sizeof g_title, "Delete \"%s\"?", picked);
        g_sure.at = 0;
        g_asking = true;
    } else if ((in & UI_IN_YES) && g_list.at == g_ntowns + 1) g_options = true;
    else if (in & (UI_IN_YES | UI_IN_START)) { chooser_take(); return true; }
    return false;
}

// ---- how far? -------------------------------------------------------------------------------------------------------------
static uint64_t g_from, g_chosen_at;
static unsigned g_first_ms, g_rest_ms;           // the last time's
static bool g_known, g_asked;

void loading_start(uint64_t now) {
    g_from = now;
    g_chosen_at = 0;
    g_asked = false;
    g_first_ms = (unsigned)settings_number("loading-1", 0);
    g_rest_ms = (unsigned)settings_number("loading-2", 0);
    g_known = g_first_ms && g_rest_ms;
    if (!g_known) { g_first_ms = 45000; g_rest_ms = 120000; }
}
void loading_asked(uint64_t now) {
    if (g_asked) return;
    g_asked = true;
    settings_set_number("loading-1", (int)(now - g_from));
}
void loading_done(uint64_t now) {
    if (!g_chosen_at) return;
    settings_set_number("loading-2", (int)(now - g_chosen_at));
    LOGI("town", "from the choice to the town: %u s", (unsigned)((now - g_chosen_at) / 1000));
}

const UiView *loading_view(uint64_t now, const char *name) {
    static UiView v;
    static char below[80];
    // The first part goes on while the user chooses: once the game waits, it is behind us
    unsigned passed = (unsigned)(now - g_from), left = g_rest_ms;
    if (!towns_wanted() && !g_chosen_at) left += passed < g_first_ms ? g_first_ms - passed : 0;
    if (towns_served() || towns_wanted()) loading_asked(now);                // (when the choice was made before that)
    if (towns_decided() && !g_chosen_at && (towns_served() || towns_wanted())) g_chosen_at = now;
    if (g_chosen_at) { unsigned t = (unsigned)(now - g_chosen_at); left = t < g_rest_ms ? g_rest_ms - t : 0; }
    float all = (float)(g_first_ms + g_rest_ms), done = 1.0f - (float)left / all;
    v.title = "Now opening";
    v.name = name;
    v.done = left ? done : 0.985f;
    v.moment = (unsigned)(now / 160);
    if (!g_known) snprintf(below, sizeof below, "This first time it takes a few minutes.");
    else if (left > 90000) snprintf(below, sizeof below, "about %u minutes left", (left + 30000) / 60000);
    else if (left > 4000) snprintf(below, sizeof below, "about %u seconds left", (left / 5000 + 1) * 5);
    else snprintf(below, sizeof below, "almost there");
    v.below = below;
    v.hint = pause_tip((unsigned)((now - g_from) / 6000));
    v.key[1] = UI_TRIANGLE " Hide";
    return &v;
}
