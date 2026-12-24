// When the town is saved.
//
// The game saves the town every 30 seconds. In a small one nobody notices. For one with 8,700 buildings it writes 2.8 MB in one frame, and that
// frame takes a Vita 0.7 seconds. So when the last save took long, the next one waits: until a minute and a half has gone by and the player does nothing
// for a moment, or for four minutes at most. After the START menu it comes at once, for there is a break anyway. What the game saves for a reason of
// its own (when it is put away or closed) isn't touched.
#include "saves.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <string.h>

enum { LONG_MS = 80, SOON_MS = 90 * 1000, LATE_MS = 240 * 1000, CALM_MS = 2500, AFTER_MENU_MS = 30 * 1000, LEFT = 2960 };           // LEFT: seconds to the next save
static void (*g_update)(char *town, uint32_t seconds);                       // (a float in an integer's register)
static void *(*g_make)(char *town, void *a);
static uint64_t g_last, g_input;
static unsigned g_took;
static bool g_soon;

void saves_busy(void) { g_input = plat_ms(); }
void saves_soon(void) { g_soon = true; }

static void *make(char *town, void *a) {
    const uint64_t from = plat_ms();
    void *save = g_make(town, a);
    g_last = plat_ms();
    g_took = (unsigned)(g_last - from);
    g_soon = false;
    return save;
}
static void update(char *town, uint32_t seconds) {
    float *left = (float *)(void *)(town + LEFT), t;
    memcpy(&t, &seconds, sizeof t);
    if (g_took >= LONG_MS && *left <= t) {
        const uint64_t now = plat_ms(), since = now - g_last;
        const bool calm = now - g_input >= CALM_MS;
        if (!(since >= LATE_MS || (since >= SOON_MS && calm) || (g_soon && since >= AFTER_MENU_MS))) *left = t + 0.5f;
    }
    g_update(town, seconds);
}

#define UPDATE 0xc391f8u
#define MAKE 0xc39dccu                           // the whole town as one message
void saves_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { UPDATE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { MAKE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "a big town is saved every 30 seconds: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_make = (void *(*)(char *, void *))so_hook_keep(m->base + MAKE, (void *)make);
    g_update = (void (*)(char *, uint32_t))so_hook_keep(m->base + UPDATE, (void *)update);
    LOGI("patch", "a big town is saved when nobody is in a hurry");
}
