// See missionmenu.h. The missions themselves are in game/missions.c.
#include "missionmenu.h"
#include "../android/bionic.h"
#include "../game/gameicons.h"
#include "../game/missions.h"
#include "../server/towns.h"
#include <stdio.h>
#include <string.h>

typedef enum { PEOPLE, MISSIONS, PARTS, PART, ASK, LEVELS } Level;           // ASK: before the first one is started
static UiView g_view[LEVELS];
static Level g_level;
static int g_person, g_mission, g_part, g_shown;                             // g_shown: where the rows of PART that are lines begin
static PartLook g_look;
static char g_last[80];                          // the part that was started last
static StartHow g_how;                           // what ASK was asked for
static char g_title[LEVELS][64], g_hint[96];
static const char *g_said;                       // instead of the page's line of help, until the next button

// ---- texts -----------------------------------------------------------------------------------------------------------------------------
// The menu's letters are the plain ones, and what comes after them are the pictures of the buttons
static void plain(char *t) {
    static const struct { const char *from, *to; } others[] = { { "\xe2\x80\x99", "'" }, { "\xe2\x80\x98", "'" }, { "\xe2\x80\x9c", "\"" }, { "\xe2\x80\x9d", "\"" }, { "\xe2\x80\xa6", "..." }, { "\xe2\x80\x93", "-" },
        { "\xe2\x80\x94", "-" }, { "\xc2\xa0", " " }, { "\xc2\xa1", "" }, { "\xc2\xbf", "" }, { "\xc3\x9f", "ss" }, { "\xe2\x84\xa2", "" }, { "\xc2\xae", "" } };
    static const char latin[] = "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYTsaaaaaaaceeeeiiiidnooooo-ouuuuyty";                          // from U+00C0 on
    char *to = t;
    for (const char *s = t; *s;) {
        const unsigned char c = (unsigned char)*s;
        if (c < 0x80) { *to++ = *s++; continue; }
        bool found = false;
        for (size_t i = 0; i < sizeof others / sizeof *others && !found; i++) {
            const size_t n = strlen(others[i].from);
            if (strncmp(s, others[i].from, n)) continue;
            for (const char *k = others[i].to; *k; k++) *to++ = *k;
            s += n;
            found = true;
        }
        if (found) continue;
        if (c == 0xc3 && ((unsigned char)s[1] & 0xc0) == 0x80) { *to++ = latin[(unsigned char)s[1] & 0x3f]; s += 2; continue; }
        s++;
        while (((unsigned char)*s & 0xc0) == 0x80) s++;                      // (one letter, of several)
        *to++ = '?';
    }
    *to = 0;
}
static void row(UiView *v, int i, const char *text, const char *value) {
    snprintf(v->row[i].text, sizeof v->row[i].text, "%s", text);
    snprintf(v->row[i].value, sizeof v->row[i].value, "%s", value);
    plain(v->row[i].text);
    plain(v->row[i].value);
}

// ---- faces -----------------------------------------------------------------------------------------------------------------------------
// The people's pictures out of the user's copy of the game, only those that are to be seen. A few milliseconds each
enum { FACES = 16, POINTS = UI_TILE_W * UI_TILE_H };
static struct { int person; bool there; } g_face[FACES];
static uint32_t *g_faces;
static const uint32_t *face_of(int person) {
    if (person < MISSIONS_PEOPLE) return NULL;
    if (!g_faces) {
        g_faces = heap_take(FACES * POINTS * sizeof *g_faces);
        for (int i = 0; i < FACES; i++) g_face[i].person = -1;
        if (!g_faces) return NULL;
    }
    const int k = person % FACES;
    uint32_t *tile = g_faces + k * POINTS;
    if (g_face[k].person != person) {
        g_face[k].person = person;
        memset(tile, 0, POINTS * sizeof *tile);
        g_face[k].there = gameicons_face(missions_face(person), tile);
    }
    return g_face[k].there ? tile : NULL;
}
void missionmenu_close(void) {
    if (g_faces) heap_give(g_faces);
    g_faces = NULL;
    missions_close();
}

// ---- the pages -------------------------------------------------------------------------------------------------------------------------
enum { HELD = 24, AROUND = 5, ASIDE = 3 };       // rows with their texts; more come when so few are left; so many at each side of the one that is picked can be seen
static const char *const g_states[] = { [PART_NOT_YET] = "not yet", [PART_CAN_BEGIN] = "can begin", [PART_RUNS] = "runs", [PART_DONE] = "done" };

static void one_row(UiView *v, int k) {          // the row k of the whole list
    const int i = k - v->from;
    char text[80], value[40] = "";
    if (g_level == PEOPLE) {
        snprintf(value, sizeof value, "%d", missions_of(k));
        row(v, i, missions_person(k), value);
    } else if (g_level == MISSIONS) {
        const int parts = missions_parts(g_person, k);
        missions_title(g_person, k, text, sizeof text);
        if (parts > 1) snprintf(value, sizeof value, "%d parts", parts);
        row(v, i, text, value);
    } else {
        const PartState s = missions_part(g_person, g_mission, k, text, sizeof text);
        row(v, i, text, g_states[s]);
    }
}
static void fill_list(int n, bool anew) {
    UiView *v = &g_view[g_level];
    v->n = n;
    if (v->at >= n) v->at = n ? n - 1 : 0;
    const bool seen = !anew && (v->at - AROUND >= v->from || !v->from) && (v->at + AROUND < v->from + HELD || v->from + HELD >= n);
    if (!seen) {
        v->from = v->at - HELD / 2 < 0 || n <= HELD ? 0 : v->at - HELD / 2 > n - HELD ? n - HELD : v->at - HELD / 2;
        for (int k = v->from; k < n && k < v->from + HELD; k++) one_row(v, k);
    }
    const int middle = v->at < ASIDE ? ASIDE : v->at >= n - ASIDE ? n - 1 - ASIDE : v->at;
    for (int k = v->from; k < n && k < v->from + HELD; k++) v->row[k - v->from].picture = g_level == PEOPLE && k >= middle - ASIDE && k <= middle + ASIDE ? face_of(k) : NULL;
}
static void fill_part(void) {
    UiView *v = &g_view[PART];
    char value[40];
    missions_look(g_person, g_mission, g_part, &g_look);
    v->from = 0;
    snprintf(value, sizeof value, g_look.missing ? "%d missing" : "all is there", g_look.missing);
    row(v, 0, "Start as in the game", value);
    row(v, 1, "Start anyway", g_look.missing ? "without them" : "at once");
    if (g_look.state != PART_RUNS) snprintf(value, sizeof value, "%s", g_look.state == PART_DONE ? "done" : "start it first");
    else if (*g_look.tap) snprintf(value, sizeof value, "tap %.30s", g_look.tap);
    else if (g_look.speaks) snprintf(value, sizeof value, "after the talk");
    else snprintf(value, sizeof value, "%d left", g_look.tasks_left);
    row(v, 2, "Finish all its tasks", value);
    g_shown = 3;
    v->n = g_shown;
    for (int i = 0; i < g_look.n; i++) {
        static const char *const states[2][3] = { { "missing", "there", "missing" }, { "to do", "done", "any job will do" } };
        char text[80];
        snprintf(text, sizeof text, "%s%s", g_look.line[i].kind == LINE_NEED ? "Needs: " : "Task: ", g_look.line[i].text);
        row(v, v->n++, text, states[g_look.line[i].kind == LINE_TASK][g_look.line[i].state]);
    }
}
static void fill(bool anew) {
    static const char *const jump = UI_CROSS " choose     " UI_DPAD " left, right: next letter     " UI_CIRCLE " back";
    UiView *v = &g_view[g_level];
    v->icon = UI_CHEATS;
    v->title = g_title[g_level];
    if (g_level == PEOPLE) { snprintf(g_title[PEOPLE], sizeof g_title[0], "Missions"); fill_list(missions_people(), anew); v->hint = jump; }
    else if (g_level == MISSIONS) { snprintf(g_title[MISSIONS], sizeof g_title[0], "%s", missions_person(g_person)); fill_list(missions_of(g_person), anew); v->hint = jump; }
    else if (g_level == PARTS) { missions_title(g_person, g_mission, g_title[PARTS], sizeof g_title[0]); fill_list(missions_parts(g_person, g_mission), anew); v->hint = UI_CROSS " choose     " UI_CIRCLE " back"; }
    else if (g_level == PART) {
        char mission[64], part[64];
        missions_title(g_person, g_mission, mission, sizeof mission);
        missions_part(g_person, g_mission, g_part, part, sizeof part);
        if (missions_parts(g_person, g_mission) > 1) snprintf(g_title[PART], sizeof g_title[0], "%.40s, %.20s", mission, part); else snprintf(g_title[PART], sizeof g_title[0], "%s", mission);
        fill_part();
        v->hint = v->at == 0 ? "When nothing is missing. A fault is a real one then." : v->at == 1 ? "Leaves out what it needs. A task may lack somebody." : v->at == 2 ? "As if they were done. Then the next part can come." :
                  g_look.line[v->at - g_shown].kind == LINE_TASK ? UI_CROSS " finishes only this task     " UI_CIRCLE " back" : UI_CIRCLE " back";
    } else {
        snprintf(g_title[ASK], sizeof g_title[0], "A town for tests");
        row(v, 0, "Copy it and start", "yours stays as it is");
        row(v, 1, "No, go back", "");
        v->n = 2;
        v->hint = "From then on you play the copy, and only that is saved.";
    }
    plain(g_title[g_level]);
    if (g_said) v->hint = g_said;
}
static void go_to(Level l, int at) { g_level = l; g_view[l].at = at; g_view[l].from = 0; fill(true); }

bool missionmenu_open(void) {
    missionmenu_close();
    if (!missions_open()) return false;
    memset(g_view, 0, sizeof g_view);
    g_said = NULL;
    // Back to the part that was started last, when it is still where it was
    const char *there = *g_last ? missions_name(g_person, g_mission, g_part) : NULL;
    if (!there || strcmp(there, g_last)) { go_to(PEOPLE, 0); return true; }
    g_view[PEOPLE].at = g_person;
    g_view[MISSIONS].at = g_mission;
    g_view[PARTS].at = g_part;
    go_to(PART, 2);
    return true;
}
UiView *missionmenu_view(void) { return &g_view[g_level]; }

// To the next mission that begins with another letter, or the one before
static void jump(int by) {
    UiView *v = &g_view[g_level];
    const int person = g_level == PEOPLE ? -1 : g_person;
    int k = v->at;
    char from = missions_letter(person, k);
    do k += by; while (k >= 0 && k < v->n && missions_letter(person, k) == from);
    if (k < 0) k = 0;
    if (k >= v->n) k = v->n - 1;
    if (by < 0 && k) for (from = missions_letter(person, k); k && missions_letter(person, k - 1) == from; ) k--;                // (to the first one with it)
    v->at = k;
}
static MissionAnswer start(StartHow how) {
    if (how == START_FAIR && g_look.missing) { g_said = "Something is missing: see below, or start anyway."; return MISSIONMENU_STAYS; }
    if (!towns_is_test()) { g_how = how; go_to(ASK, 0); return MISSIONMENU_STAYS; }
    if (missions_start(g_person, g_mission, g_part, how)) {
        snprintf(g_last, sizeof g_last, "%s", missions_name(g_person, g_mission, g_part));
        return MISSIONMENU_GOES_ON;
    }
    g_said = "It can't be started now.";
    return MISSIONMENU_STAYS;
}
static MissionAnswer finish(int task) {
    if (!towns_is_test()) g_said = "Start it from here first: that makes a copy.";
    else if (g_look.state != PART_RUNS) g_said = "It doesn't run: start it first.";
    else if (*g_look.tap) { snprintf(g_hint, sizeof g_hint, "%.30s has a \"!\" and waits: tap him or her.", g_look.tap); g_said = g_hint; }
    else if (g_look.speaks) g_said = "Somebody still talks. Play on, then come back.";
    else if (missions_finish(g_person, g_mission, g_part, task)) return MISSIONMENU_GOES_ON;
    return MISSIONMENU_STAYS;
}

MissionAnswer missionmenu_press(unsigned in, int where) {
    UiView *v = &g_view[g_level];
    if (where != UI_NOTHING) in |= ui_from_touch(v, where);
    if (!in) return MISSIONMENU_STAYS;
    g_said = NULL;
    MissionAnswer answer = MISSIONMENU_STAYS;
    if (ui_move(v, in)) {}
    else if ((in & (UI_IN_LEFT | UI_IN_RIGHT)) && (g_level == PEOPLE || g_level == MISSIONS)) jump(in & UI_IN_RIGHT ? 1 : -1);
    else if (in & (UI_IN_BACK | UI_IN_START)) {
        if (g_level == PEOPLE) return MISSIONMENU_BACK;
        g_level = g_level == ASK ? PART : g_level == PART && missions_parts(g_person, g_mission) == 1 ? MISSIONS : (Level)(g_level - 1);
        fill(true);
        return MISSIONMENU_STAYS;
    } else if (!(in & UI_IN_YES)) return MISSIONMENU_STAYS;
    else if (g_level == PEOPLE) { if (missions_of(v->at)) { g_person = v->at; go_to(MISSIONS, 0); return MISSIONMENU_STAYS; } g_said = "There are none."; }
    else if (g_level == MISSIONS) { g_mission = v->at; g_part = 0; go_to(missions_parts(g_person, g_mission) == 1 ? PART : PARTS, 0); return MISSIONMENU_STAYS; }
    else if (g_level == PARTS) { g_part = v->at; go_to(PART, 0); return MISSIONMENU_STAYS; }
    else if (g_level == ASK) {
        const bool yes = v->at == 0;
        g_level = PART;
        if (yes && !towns_make_test()) g_said = "The copy could not be made: is the memory card full?";
        else if (yes) answer = start(g_how);
    }
    else if (v->at < 2) answer = start(v->at ? START_ANYWAY : START_FAIR);
    else if (v->at == 2) answer = finish(-1);
    else if (g_look.line[v->at - g_shown].kind == LINE_TASK) answer = finish(g_look.line[v->at - g_shown].task);
    fill(false);
    return answer;
}
