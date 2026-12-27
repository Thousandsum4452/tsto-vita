// See language.h.
#include "language.h"
#include "../content/packages.h"
#include "../core/log.h"
#include "../jni/java_side.h"
#include <string.h>

static const struct { const char *code, *name; } g_languages[LANGUAGES] = {
    { "en", "English" }, { "it", "Italiano" }, { "es", "Espanol" }, { "fr", "Francais" }, { "de", "Deutsch" }, { "nl", "Nederlands" },
    { "pt", "Portugues" }, { "da", "Dansk" }, { "no", "Norsk" }, { "sv", "Svenska" }, { "ru", "Russian" }, { "tr", "Turkish" },
    { "th", "Thai" }, { "ko", "Korean" }, { "zh", "Chinese" }, { "tc", "Chinese, traditional" } };
static bool g_there[LANGUAGES] = { true };       // (English always: without it the game doesn't start at all)
static int g_started;

const char *language_name(int i) { return g_languages[i].name; }
bool language_there(int i) { return g_there[i]; }
int language_started(void) { return g_started; }
int language_now(void) {
    const char *set = java_pref_get("language");
    for (int i = 0; set && i < LANGUAGES; i++) if (!strcmp(set, g_languages[i].code)) return i;
    return 0;
}
bool language_choose(int i) {
    if (i < 0 || i >= LANGUAGES || !g_there[i]) return false;
    java_pref_set("language", g_languages[i].code);
    return true;
}
bool languages_check(void) {
    int there = 0;
    for (int i = 1; i < LANGUAGES; i++) there += g_there[i] = packages_language(g_languages[i].code);
    const int set = language_now();
    g_started = g_there[set] ? set : 0;
    LOGI("language", "%d besides English have their files; set: %s", there, g_languages[set].code);
    if (g_there[set]) return false;
    LOGW("language", "the files for %s are not on the card: English again", g_languages[set].name);
    java_pref_set("language", "en");
    return true;
}
