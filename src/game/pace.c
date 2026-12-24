// How often the town gets its turn when frames are long.
//
// A frame is two things: everything in the town goes on by a moment, and then it is drawn. In a very big town on a Vita both take a tenth of a
// second and more, and moving over the map is four jerks a second. Nobody sees whether somebody takes four steps a second or two bigger ones, but
// everybody sees the map jump. So when frames are long the town gets its turn in every second one, or every third, with the time of all of them;
// it is drawn in each. With short frames nothing changes. (START > Performance mode: in every third one from the start.)
//
// The buildings ask for places for their pictures in their turn (pages.c). At the start of every frame the game takes all places back, and what has none
// isn't drawn. So a frame without a turn leaves the places as they were in the last one: nothing is taken back, and nothing is shared out.
#include "pace.h"
#include "unseen.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <string.h>

enum { SHORT_MS = 30, LONG_MS = 45, LESS_LONG_MS = 65, VERY_LONG_MS = 110 };         // of a frame, on average
static void (*g_town)(void *land, uint32_t seconds);                         // (a float in an integer's register)
static void (*g_take_back)(void *pages);         // all places
static float g_waited;
static const void *g_land;
static bool g_only_draws, g_had_town;            // the town had its turn, or would have had it, in the frame before

bool pace_only_draws(void) { return g_only_draws; }

static unsigned g_every = 1;
static bool g_fast;                              // START > Performance mode: the drawing goes first
void pace_fast(bool on) { g_fast = on; }
unsigned pace_steps(void) { return g_every == 1 ? 1 : g_fast ? 3 : 2; }

static unsigned every(void) {                    // the town has its turn in every such frame
    static uint64_t last;
    static unsigned average;                     // of a frame, in 1/16 ms
    const uint64_t now = plat_ms();
    const unsigned took = now - last < 1000 ? (unsigned)(now - last) * 16 : average;
    last = now;
    average += (int)(took - average) / 16;
    const unsigned ms = average / 16;
    if (ms < SHORT_MS) g_every = 1;            // (between SHORT and LONG it stays as it is, so it doesn't change all the time)
    else if (g_fast) { if (ms > LONG_MS) g_every = 3; }
    else if (ms > VERY_LONG_MS) g_every = 3;
    else if (g_every == 3 ? ms < LESS_LONG_MS : ms > LONG_MS) g_every = 2;
    return g_every;
}
static void take_back(void *pages) {             // the start of a frame
    static unsigned k;
    const unsigned n = every();
    g_only_draws = g_had_town && ++k % n != 0;
    g_had_town = false;
    if (!g_only_draws) g_take_back(pages);
}
static uint32_t g_us, g_turns;
PaceCount pace_count(void) {
    const PaceCount c = { g_every, g_turns, g_us / 1000 };
    g_us = g_turns = 0;
    return c;
}
static void town(void *land, uint32_t seconds) {
    float t;
    memcpy(&t, &seconds, sizeof t);
    if (land != g_land) { g_land = land; g_waited = 0; g_only_draws = false; }                          // (another town: a friend's)
    g_had_town = true;
    g_waited += t;
    if (g_only_draws) return;
    memcpy(&seconds, &g_waited, sizeof seconds);
    g_waited = 0;
    unseen_turn();
    const uint64_t from = plat_us();
    g_town(land, seconds);
    g_us += (uint32_t)(plat_us() - from);
    g_turns++;
}

#define TOWN 0x1001500u
#define TAKE_BACK 0x134c584u
void pace_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { TOWN, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { TAKE_BACK, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe590001cu } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "the town gets its turn in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_town = (void (*)(void *, uint32_t))so_hook_keep(m->base + TOWN, (void *)town);
    g_take_back = (void (*)(void *))so_hook_keep(m->base + TAKE_BACK, (void *)take_back);
    LOGI("patch", "when frames are long the town is drawn more often than it has its turn");
}
