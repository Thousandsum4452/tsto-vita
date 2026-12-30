// See fixmenu.h.
#include "fixmenu.h"
#include "card.h"
#include "../core/log.h"
#include "../game/game.h"
#include "../game/gameicons.h"
#include "../game/missions.h"
#include "../platform/platform.h"
#include "../server/towns.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { FIX, LEAVE };                             // the two buttons; FIX is always the one it begins on
static UiView g_view;
static UiCard g_card;
static bool g_asked, g_done;
static GameIcon g_who;                           // from the user's own game: somebody with a hard hat and a hammer
static char g_count[64], g_kept[64], g_big[64], g_waits[80];

static void say(int i, const char *text) { snprintf(g_view.row[i].text, sizeof g_view.row[i].text, "%s", text); }
static void ask(void) {
    const int n = missions_stuck();
    g_card = (UiCard){
        .head = g_asked ? CARD_OOPS : CARD_FIX,
        .who = { g_who.pixels, g_who.w, g_who.h },
        .big = { "Earlier versions had a bug: some", "missions could never be finished." },
        .line = { "Missions that began too early start again, in their turn.", "Missions that need friends or a login online count as done.",
                  "Nothing else changes, and a copy of your town is kept." },
        .count = g_count,
        .foot = g_asked ? "You can also do it later: " UI_START " > Cheats > Fix missions." : missions_fix_choice() == FIX_ON ? "It is on: most new ones are fixed by themselves." : "From then on, most new ones are fixed by themselves." };
    snprintf(g_count, sizeof g_count, n ? n == 1 ? "1 stuck mission in this town" : "%d stuck missions in this town" : "None is stuck in this town now", n);
    memset(&g_view, 0, sizeof g_view);
    g_view.card = &g_card;
    g_view.n = 2;
    g_view.at = FIX;
    say(FIX, "Fix them");
    say(LEAVE, g_asked ? "No, thanks" : "Back");
}
static void tell(int fixed, bool full) {
    g_done = true;
    g_card = (UiCard){ .head = full ? CARD_OOPS : CARD_FIXED, .who = { g_who.pixels, g_who.w, g_who.h }, .glad = !full, .count = NULL };
    if (full) {
        g_card.big[0] = "There is no room for the copy.";
        g_card.big[1] = "So nothing was changed.";
        g_card.line[0] = "Make some room on the memory card, then try again:";
        g_card.line[1] = UI_START " > Cheats > Fix missions.";
    } else {
        snprintf(g_big, sizeof g_big, fixed == 1 ? "1 mission was put right." : "%d missions were put right.", fixed);
        g_card.big[0] = fixed ? g_big : "Nothing was stuck here.";
        g_card.big[1] = "Have fun playing on!";
        g_card.line[0] = "Most are fixed by themselves now. Still one? Come back here.";
        g_card.line[1] = *g_kept ? g_kept : NULL;
        if (missions_waiting(g_waits, sizeof g_waits)) g_card.line[*g_kept ? 2 : 1] = g_waits;
    }
    g_view.n = 1;
    g_view.at = 0;
    say(0, "OK");
}

bool fixmenu_wanted(void) {
    enum { SETTLED = 4000, FRAMES = 20, A_WHILE = 5 };                       // the level from which on a town may have had them
    static uint64_t since;
    static int frames;
    static bool over;
    if (over) return false;
    if (game_stage() != GAME_IN_TOWN) { since = 0; frames = 0; return false; }
    if (!since) since = plat_ms();
    if (++frames < FRAMES || plat_ms() - since < SETTLED) return false;
    over = true;                                 // (decided once per start)
    if (missions_fix_choice() != FIX_NOT_ASKED) return false;
    Town t[40];
    const int n = towns_list(t, 40);
    for (int i = 0; i < n; i++) if (!strcmp(t[i].name, towns_chosen())) return t[i].started && t[i].level >= A_WHILE;
    return false;
}

void fixmenu_open(bool asked) {
    g_asked = asked;
    g_done = false;
    *g_kept = 0;
    player_card(true);
    if (!g_who.pixels) g_who = gameicons_large("unlock_mascot_steamroller.rgb", 178, 262);
    ask();
    LOGI("mission", "the player is asked about the missions (%s): %s", asked ? "by itself" : "Cheats", g_count);
}
UiView *fixmenu_view(void) { return &g_view; }
void fixmenu_close(void) {
    free(g_who.pixels);
    g_who = (GameIcon){ 0 };
    g_card.who = (Sprite){ 0 };
    player_card(false);
}

static void fix(void) {
    const int stuck = missions_stuck();
    char name[48];
    if (stuck && !towns_is_test()) {
        if (!towns_copy_as(towns_chosen(), "before fix", name, sizeof name)) { tell(0, true); return; }
        snprintf(g_kept, sizeof g_kept, "Kept as it was: \"%.40s\"", name);
    }
    missions_fix_choose(FIX_ON);
    tell(missions_fix(), false);
}
FixAnswer fixmenu_press(unsigned in, int where) {
    if (where >= 0 && where < g_view.n) { g_view.at = where; in |= UI_IN_YES; }
    if (!in || ui_move(&g_view, in)) return FIXMENU_STAYS;
    if (g_done) return in & (UI_IN_YES | UI_IN_BACK) ? FIXMENU_LEAVES : FIXMENU_STAYS;
    if ((in & UI_IN_YES) && g_view.at == FIX) { fix(); return FIXMENU_STAYS; }
    if (!(in & (UI_IN_YES | UI_IN_BACK))) return FIXMENU_STAYS;
    if (g_asked) { missions_fix_choose(FIX_OFF); LOGI("mission", "the player wants no fix"); }
    return FIXMENU_LEAVES;
}
