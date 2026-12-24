// How often the town gets its turn when frames are long.
//
// A frame is two things: everything in the town goes on by a moment, and then it is drawn. In a very big town on a Vita both take a tenth of a
// second and more, and moving over the map is four jerks a second. Nobody sees whether somebody takes four steps a second or two bigger ones, but
// everybody sees the map jump. So when frames are long the town gets its turn in every second one, or every third, with the time of all of them;
// it is drawn in each. With short frames nothing changes. (START > Performance mode: up to four frames share a turn, else two.)
//
// The buildings ask for places for their pictures in their turn (pages.c). At the start of every frame the game takes all places back, and what has none
// isn't drawn. So a frame without a turn leaves the places as they were in the last one: nothing is taken back, and nothing is shared out.
#include "pace.h"
#include "unseen.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <string.h>

// How many frames share a turn: as many as it takes for 30 pictures a second, and no more. What drawing takes and what a turn takes is measured. And when they come
// to less than that on average, each picture stays for two of the screen's: the two that are drawn in no time are ready before it is their turn, the
// third one has their time as well, and what is seen are 30 even steps a second. (The graphics keep up to two finished pictures.)
enum { MOST_FAST = 4, FRAMES_THE_SAME = 20, UNUSUAL_US = 400000 };
#define WANTED 30.0f                             // ms for a frame: 33.3 are there, and a little is left for what isn't measured
#define FAR_TOO_LONG 60.0f
#define SMOOTH 14.5f                             // so short: 60 pictures a second
static struct { float draws, turn; uint32_t turn_us; } g_cost = { 10, 10, 0 };       // ms, on average; of the turn in this frame
static void (*g_town)(void *land, uint32_t seconds);                         // (a float in an integer's register)
static void (*g_take_back)(void *pages);         // all places
static float g_waited;
static const void *g_land;
static bool g_only_draws, g_had_town;            // the town had its turn, or would have had it, in the frame before

static uint32_t g_turn;
bool pace_only_draws(void) { return g_only_draws; }
uint32_t pace_turn(void) { return g_turn; }

static unsigned g_every = 1;
static bool g_fast;                              // START > Performance mode: the drawing goes first
void pace_fast(bool on) { g_fast = on; }
unsigned pace_steps(void) { return g_every == 1 ? 1 : g_fast ? 3 : 2; }

static float with(unsigned n) { return g_cost.draws + g_cost.turn / (float)n; }
void pace_worked(uint32_t us) {                  // so long the game took for this frame
    if (us > UNUSUAL_US) return;
    const float turn = (float)g_cost.turn_us * 1e-3f, draws = (float)us * 1e-3f - turn;
    g_cost.draws += (draws - g_cost.draws) / 12;
    if (g_cost.turn_us) g_cost.turn += (turn - g_cost.turn) / 6;
}
static unsigned every(void) {                    // the town has its turn in every such frame
    static unsigned since;
    if (++since < FRAMES_THE_SAME) return g_every;
    const unsigned most = g_fast ? MOST_FAST : with(2) > FAR_TOO_LONG ? 3 : 2;
    unsigned more = 1, fewer = 1;                // (between the two it stays as it is, so it doesn't change all the time)
    while (more < most && with(more) > WANTED) more++;
    while (fewer < most && with(fewer) > WANTED - 2.5f) fewer++;
    const unsigned n = g_every < more ? more : g_every > fewer ? fewer : g_every;
    if (n != g_every) { g_every = n; since = 0; }
    return n;
}
unsigned pace_screens(void) {                    // for so many of the screen's pictures (60 a second) each of ours is to be seen
    static unsigned n = 1;
    const float ms = with(g_every);
    if (g_every == 1 && ms < (n == 1 ? SMOOTH + 1.5f : SMOOTH)) n = 1;
    else n = ms < (n == 2 ? 34.5f : 32.5f) ? 2 : 1;
    return n;
}
static void take_back(void *pages) {             // the start of a frame
    static unsigned k;
    const unsigned n = every();
    g_only_draws = g_had_town && ++k % n != 0;
    g_had_town = false;
    g_cost.turn_us = 0;
    if (!g_only_draws) g_take_back(pages);
}
static uint32_t g_us, g_turns;
PaceCount pace_count(void) {
    const PaceCount c = { g_every, g_turns, g_us / 1000, pace_screens(), g_cost.draws };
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
    g_turn++;
    unseen_turn();
    const uint64_t from = plat_us();
    g_town(land, seconds);
    work_end(WORK_TURN, from, 0);
    g_cost.turn_us = (uint32_t)(plat_us() - from);
    g_us += g_cost.turn_us;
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
