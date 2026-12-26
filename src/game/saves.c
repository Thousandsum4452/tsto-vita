// When the town is saved.
//
// The game saves the town every 30 seconds. In a small one nobody notices. For one with 8,700 buildings it writes 2.8 MB in one frame, and that
// frame takes a Vita 0.7 seconds. So when the last save took long, the next one waits: until a minute and a half has gone by and the player does nothing
// for a moment, or for four minutes at most. And never while the one before is still on its way to the card (heap.c). After the START menu it comes at once, for there is a break anyway. What the game saves for a reason of
// its own (when it is put away or closed) isn't touched.
#include "saves.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdbool.h>
#include <string.h>

enum { LONG_MS = 80, SOON_MS = 90 * 1000, LATE_MS = 240 * 1000, CALM_MS = 2500, AFTER_MENU_MS = 30 * 1000, LEFT = 2960 };           // LEFT: seconds to the next save
static void (*g_update)(char *town, uint32_t seconds);                       // (a float in an integer's register)
static void *(*g_make)(char *town, void *a);
static uint64_t g_last, g_input;
static unsigned g_took;
static bool g_soon, g_closing;

void saves_busy(void) { g_input = plat_ms(); }
void saves_soon(void) { g_soon = true; }
void saves_closing(void) { g_closing = true; }

static void *make(char *town, void *a) {
    const uint64_t from = plat_ms();
    void *save = g_make(town, a);
    g_last = plat_ms();
    g_took = (unsigned)(g_last - from);
    g_soon = false;
    return save;
}
// Whenever the player's money or donuts change for a reason that counts, the town is saved at once, also while the save before is still under way. Each of them holds two or three pieces of
// 3 MB, and waits for more: up to 0.4.5 donuts taken twice in a row were the end. Now the second one comes when the first is done, and one is enough for all that changed meanwhile
static void (*g_changed)(char *town, void *event);
static char *g_later;                            // the town that is to be saved then
static void changed(char *town, void *event) {
    if (work_is_main_thread() && heap_rooms_in_use() && !g_closing) g_later = town;
    else g_changed(town, event);
}
static void update(char *town, uint32_t seconds) {
    if (g_later == town && !heap_rooms_in_use()) { g_later = NULL; g_changed(town, NULL); }          // (the event is only for other threads)
    float *left = (float *)(void *)(town + LEFT), t;
    memcpy(&t, &seconds, sizeof t);
    if (g_took >= LONG_MS && *left <= t) {
        const uint64_t now = plat_ms(), since = now - g_last;
        const bool calm = now - g_input >= CALM_MS;
        if (heap_rooms_in_use() || !(since >= LATE_MS || (since >= SOON_MS && calm) || (g_soon && since >= AFTER_MENU_MS))) *left = t + 0.5f;
    }
    g_update(town, seconds);
}

// The squares of the town's ground as letters: P one kind of mark, G nothing, a to p which sides have a neighbour. 340,000 of them in each save, by three calls each
static void squares_as_text(const uint8_t *square, int n, char *out) {
    for (int i = 0; i < n; i++, square += 8) {
        uint16_t f;
        memcpy(&f, square + 4, sizeof f);
        out[i] = f & 32 ? 'P' : f & 16 ? (char)('a' + (f & 15)) : 'G';
    }
}

// ---- old saves go ----------------------------------------------------------------------------------------------------------------
// After each reply of the server the game throws away the copy it had kept of what it sent. For that it waits until no other file is being saved: up to 0.4.5 the picture stood
// still for as long as the town was on its way to the card, half a second to two seconds after everything that has to do with donuts. A thread of its own waits just as well.
enum { MOST = 16, NAME = 200, STACK = 64 << 10 };
static void (*g_drop)(const char *name);
static struct { char name[NAME]; } g_old[MOST];
static unsigned g_put, g_done;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_more = PTHREAD_COND_INITIALIZER;
static void *drop_all(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HELPS);
    for (;;) {
        char name[NAME];
        pthread_mutex_lock(&g_lock);
        while (g_put == g_done) pthread_cond_wait(&g_more, &g_lock);
        memcpy(name, g_old[g_done % MOST].name, NAME);
        pthread_mutex_unlock(&g_lock);
        g_drop(name);
        pthread_mutex_lock(&g_lock);
        g_done++;
        pthread_mutex_unlock(&g_lock);
    }
    return NULL;
}
static void drop(const char *name) {
    static bool runs;
    if (work_is_main_thread() && strlen(name) < NAME) {
        if (!runs) {
            pthread_t t;
            pthread_attr_t a;
            pthread_attr_init(&a);
            pthread_attr_setstacksize(&a, STACK);
            pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
            runs = pthread_create(&t, &a, drop_all, NULL) == 0;
            pthread_attr_destroy(&a);
        }
        pthread_mutex_lock(&g_lock);
        const bool ok = runs && g_put - g_done < MOST;
        if (ok) strcpy(g_old[g_put++ % MOST].name, name);
        pthread_cond_signal(&g_more);
        pthread_mutex_unlock(&g_lock);
        if (ok) return;
    }
    g_drop(name);
}

#define UPDATE 0xc391f8u
#define CHANGED 0xc3f810u                        // (town, event)
#define SQUARES_AS_TEXT 0x1071330u               // (squares, how many, out)
#define DROP 0xc0a92cu                           // (name): that save and the copy of it
#define MAKE 0xc39dccu                           // the whole town as one message
void saves_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { SQUARES_AS_TEXT, { 0xe92d4df0u, 0xe28db018u, 0xe1a08002u, 0xe1a04001u } }, { CHANGED, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd04cu, 0xe1a05001u } }, { DROP, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd08cu, 0xe1a06000u } }, { UPDATE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { MAKE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "a big town is saved every 30 seconds: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_make = (void *(*)(char *, void *))so_hook_keep(m->base + MAKE, (void *)make);
    g_update = (void (*)(char *, uint32_t))so_hook_keep(m->base + UPDATE, (void *)update);
    so_hook_arm(m->base + SQUARES_AS_TEXT, (void *)squares_as_text);
    g_changed = (void (*)(char *, void *))so_hook_keep(m->base + CHANGED, (void *)changed);
    g_drop = (void (*)(const char *))so_hook_keep(m->base + DROP, (void *)drop);
    LOGI("patch", "a big town is saved when nobody is in a hurry");
}
