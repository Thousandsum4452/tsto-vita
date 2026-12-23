// Free donuts. The game gives them to itself, in the way its own scripts do it (User::addCurrencyAmount, libscorpio 0xcb2224),
// and tells the server, which keeps them (server/town.c, extraLandUpdate).
#include "donuts.h"
#include "game.h"
#include "../core/log.h"
#include <stdint.h>
#include <string.h>

#define USER 0xfca14cu                           // the player: void *(void)
#define GIVE 0xfcaafcu                           // void (player, what, why, 38, 0.0f, 46, true)
typedef struct { void *others; int donuts, money, unused; } Amount;
static uintptr_t g_base;

bool donuts_give(int how_many) {
    void *user = g_base && game_stage() == GAME_IN_TOWN ? ((void *(*)(void))(g_base + USER))() : NULL;
    if (!user) return false;
    Amount what = { .donuts = how_many };
    ((void (*)(void *, const Amount *, const char *, int, int, int, int))(g_base + GIVE))(user, &what, "Script Program Granted Donuts", 38, 0, 46, 1);
    LOGI("town", "%d donuts given (START menu)", how_many);
    return true;
}

void donuts_apply(const SoModule *m) {
    static const uint32_t user[4] = { 0xe59f0008u, 0xe08f0000u, 0xe5900004u, 0xe12fff1eu }, give[4] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u };
    if (m && !memcmp((const void *)(m->base + GIVE), give, sizeof give) && !memcmp((const void *)(m->base + USER), user, sizeof user)) g_base = m->base;
    else LOGW("town", "no free donuts: the library is not the one this was written for");
}
