// How often the town gets its turn when frames are long.
//
// A frame is two things: everything in the town goes on by a moment, and then it is drawn. In a very big town on a Vita both take a tenth of a
// second and more, and moving over the map is four jerks a second. Nobody sees whether somebody takes four steps a second or two bigger ones, but
// everybody sees the map jump. So when frames are long the town gets its turn in every second one, or every third, with the time of all of them;
// it is drawn in each. With short frames nothing changes. (START > Performance mode: up to four frames share a turn; else two, or three when that isn't enough.)
// And a frame without a turn takes a fraction of the others: the town is drawn once more as it was, seen from where the map is now (still.c).
//
// And the turn itself comes in two halves. It takes as long as two whole pictures of the screen may, so in every second or third frame something was late: the map moved
// in steps of 33, 33 and 60 ms. Now the buildings have their turn in the frame before the one in which the town is drawn anew, and people, cars, quests and all else in that one; or
// all of them in the frame before, when drawing takes longer than that: whatever makes the longest frame the shortest. Each has its turn as often as before.
//
// The buildings ask for places for their pictures in their turn (pages.c). At the start of every frame the game takes all places back, and what has none
// isn't drawn. So a frame without a turn leaves the places as they were in the last one: nothing is taken back, and nothing is shared out.
#include "pace.h"
#include "faraway.h"
#include "pages.h"
#include "still.h"
#include "unseen.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <string.h>

// How many frames share a turn: as many as it takes, and no more. What each kind of frame takes is measured: one with the first half of a turn, one with the second half and the town
// drawn anew, and one that only shows it again.
// When every one of them is ready in time for the next picture of the screen, there are 60 a second. Else each stays for two: when they come to less than that on average, those
// that are drawn in no time are ready before it is their turn, and the others have their time as well, so what is seen are 30 even steps a second. (The graphics keep up to two finished
// pictures.) Anything in between would be steps of one and of two pictures in turns: more of them, and it looks worse.
enum { MOST_FAST = 4, FRAMES_THE_SAME = 20, UNUSUAL_US = 400000 };
#define WANTED 30.0f                             // ms for a frame: 33.3 are there, and a little is left for what isn't measured
#define SMOOTH 14.0f                             // so short: 60 pictures a second
#define SMOOTH_STILL 15.6f                       // and when it does that already
static struct { float draws, again, turn, first; uint32_t turn_us; } g_cost = { 10, 10, 10, 5, 0 };         // ms, on average. again: a frame that shows the town as it was (still.c); first: the first half of the turn, or 0
static void (*g_town)(void *land, uint32_t seconds);                         // (a float in an integer's register)
static void (*g_take_back)(void *pages);         // all places
static struct { float all, buildings, start; } g_waited;                     // the time since their last turn: all but the buildings, the buildings, and what comes before both in the game's code
static enum { WHOLE, FIRST, SECOND } g_half;     // which part of the turn is had now
static bool g_early;                             // it is had in the frame before the one that draws the town
static bool g_all_early;                         // and all of it
static uint64_t g_begun_us;
static bool g_can_halve, g_first, g_first_done;  // first: this frame has the first half; done: the next one has only the other
static uint32_t g_first_us;
void pace_can_halve(void) { g_can_halve = true; }
bool pace_early(void) { return g_early; }
bool pace_had_turn(void) { return g_cost.turn_us != 0; }
static const void *g_land;
static bool g_only_draws, g_had_town;            // the town had its turn, or would have had it, in the frame before

static uint32_t g_turn;
bool pace_only_draws(void) { return g_only_draws; }
uint32_t pace_turn(void) { return g_turn; }

static unsigned g_every = 1;
static bool g_fast;                              // START > Performance mode: the drawing goes first
void pace_fast(bool on) { g_fast = on; }
bool pace_is_fast(void) { return g_fast; }
static bool g_steady;                            // START > Frame rate: 30 a second also where 60 could be had, so it doesn't go from the one to the other
void pace_steady(bool on) { g_steady = on; }

static float with(unsigned n) { return (g_cost.turn + g_cost.draws + g_cost.again * (float)(n - 1)) / (float)n; }
static float longest(unsigned n) {               // of the frames that share a turn
    if (n < 2 || !g_can_halve) return g_cost.draws + g_cost.turn;
    const float one = g_cost.again + g_cost.first, other = g_cost.draws + g_cost.turn - g_cost.first, all = g_cost.again + g_cost.turn;
    const float halves = one > other ? one : other, early = all > g_cost.draws ? all : g_cost.draws;
    if (g_all_early ? halves < early - 2 : early < halves - 2) g_all_early = !g_all_early;
    return g_all_early ? early : halves;
}
// 60 a second are more than the game's part of a frame: the graphics have to be done in time as well. Whether they are shows when it is tried
static struct { bool on; float ms; unsigned frames; uint64_t last_us, not_before; } g_smooth;
static unsigned smooth(void) {                   // so many frames share a turn at 60 a second; 0: it can't be done
    const float most = g_smooth.on ? SMOOTH_STILL : SMOOTH;
    return longest(1) <= most ? 1 : longest(2) <= most ? 2 : 0;
}
static void watch_smooth(void) {
    enum { LOOKS = 90, AGAIN_US = 20000000 };
    const uint64_t now = plat_us();
    const float ms = (float)(now - g_smooth.last_us) * 1e-3f;
    g_smooth.last_us = now;
    const bool can = !g_steady && smooth() && now >= g_smooth.not_before;
    if (can != g_smooth.on) { g_smooth.on = can; g_smooth.frames = 0; g_smooth.ms = 0; }
    if (!g_smooth.on || ms > 100) return;
    g_smooth.ms += ms;
    if (++g_smooth.frames < LOOKS) return;
    if (g_smooth.ms > 18.5f * LOOKS) { g_smooth.on = false; g_smooth.not_before = now + AGAIN_US; }          // (16.7 each, if all had been in time)
    g_smooth.frames = 0;
    g_smooth.ms = 0;
}
unsigned pace_steps(void) { return g_every == 1 || g_smooth.on ? 1 : 2; }
void pace_worked(uint32_t us) {                  // so long the game took for this frame
    watch_smooth();
    if (us > UNUSUAL_US) return;
    const float turn = (float)g_cost.turn_us * 1e-3f, draws = (float)us * 1e-3f - turn;
    if (still_was_used()) g_cost.again += (draws - g_cost.again) / 12;
    else {
        g_cost.draws += (draws - g_cost.draws) / 12;
        if (g_only_draws) g_cost.again += (draws - g_cost.again) / 12;       // (it could have been: so far that is what one takes)
    }
    if (g_first) { g_first_us = g_cost.turn_us; return; }
    if (g_cost.turn_us || g_first_us) g_cost.turn += (turn + (float)g_first_us * 1e-3f - g_cost.turn) / 6;
    g_first_us = 0;
}
static bool g_split;
void pace_split(bool on) { g_split = on; }
static unsigned every(void) {                    // the town has its turn in every such frame
    if (g_split) return g_every = 1;             // (the map is moved by another thread in between: gfx/show.c)
    static unsigned since;
    if (++since < FRAMES_THE_SAME) return g_every;
    const unsigned most = g_fast ? MOST_FAST : with(2) > WANTED + 3 ? 3 : 2;
    unsigned more = 1, fewer = 1;                // (between the two it stays as it is, so it doesn't change all the time)
    while (more < most && with(more) > WANTED) more++;
    while (fewer < most && with(fewer) > WANTED - 2.5f) fewer++;
    const unsigned n = g_smooth.on ? smooth() : g_every < more ? more : g_every > fewer ? fewer : g_every;
    if (n && n != g_every) { g_every = n; since = 0; }
    return g_every;
}
unsigned pace_screens(void) {                    // for so many of the screen's pictures (60 a second) each of ours is to be seen
    static unsigned n = 1;
    const float ms = with(g_every);
    if (g_smooth.on) n = 1;
    else n = ms < (n == 2 ? 34.5f : 32.5f) ? 2 : 1;
    return n;
}
static void take_back(void *pages) {             // the start of a frame
    static unsigned k;
    const unsigned n = every();
    longest(2);                                  // (which way to halve it is better)
    g_only_draws = g_had_town && ++k % n != 0;
    g_first = g_can_halve && g_only_draws && (k + 1) % n == 0;
    g_had_town = false;
    g_cost.turn_us = 0;
    if (!g_only_draws) { g_take_back(pages); pages_ask_now(); }
}
static uint32_t g_us, g_turns;
PaceCount pace_count(void) {
    const PaceCount c = { g_every, g_turns, g_us / 1000, pace_screens(), g_cost.draws, g_cost.again };
    g_us = g_turns = 0;
    return c;
}
static uint32_t bits(float f) { uint32_t b; memcpy(&b, &f, sizeof b); return b; }
// In the middle of the game's turn of the town, where it goes through the buildings (patches.S). How much time the rest has, and in the upper half 1: the rest has to wait
uint64_t pace_buildings(void *land, uint32_t seconds);
uint64_t pace_buildings(void *land, uint32_t seconds) {
    (void)seconds;
    if (g_half != SECOND) {
        const float t = g_waited.buildings;
        g_waited.buildings = 0;
        faraway_turn(land, bits(t));
    }
    if (g_half != SECOND) g_cost.first += ((float)(plat_us() - g_begun_us) * 1e-3f - g_cost.first) / 6;
    if (g_half == FIRST) return 1ull << 32;
    const float all = g_waited.all;
    g_waited.all = 0;
    return bits(all);
}
static void town(void *land, uint32_t seconds) {
    float t;
    memcpy(&t, &seconds, sizeof t);
    if (land != g_land) {                        // another town: a friend's
        g_land = land;
        memset(&g_waited, 0, sizeof g_waited);
        g_only_draws = g_first = g_first_done = false;
    }
    g_had_town = true;
    g_waited.all += t;
    g_waited.buildings += t;
    g_waited.start += t;
    if (g_only_draws && !g_first) return;
    static bool all_done;
    const bool nothing_left = !g_first && g_first_done && all_done;
    g_half = g_first ? g_all_early ? WHOLE : FIRST : g_first_done ? SECOND : WHOLE;
    g_first_done = g_first;
    if (!g_first) { g_turn++; g_turns++; }
    if (nothing_left) return;
    if (g_first) all_done = g_all_early;
    if (g_half != FIRST) unseen_turn();
    g_early = g_first;
    seconds = bits(g_waited.start);
    g_waited.start = 0;
    const uint64_t from = g_begun_us = plat_us();
    g_town(land, seconds);
    g_half = WHOLE;
    g_early = false;
    work_end(WORK_TURN, from, 0);
    g_cost.turn_us = (uint32_t)(plat_us() - from);
    g_us += g_cost.turn_us;
}

// The trains have a turn of their own, after the town's. In a frame that shows the town as it was nobody sees them move: they do with the next turn, by the time of both
static void (*g_trains)(void *all, uint32_t seconds);
static void trains(void *all, uint32_t seconds) {
    static float waited;
    float t;
    memcpy(&t, &seconds, sizeof t);
    waited += t;
    if (g_only_draws && waited < 1) return;
    g_trains(all, bits(waited));
    waited = 0;
}

#define TOWN 0x1001500u
#define TRAINS 0x103de58u
#define TAKE_BACK 0x134c584u
void pace_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { TOWN, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { TAKE_BACK, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe590001cu } },
        { TRAINS, { 0xe92d4c70u, 0xe28db010u, 0xe1a05000u, 0xe5d00018u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "the town gets its turn in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_town = (void (*)(void *, uint32_t))so_hook_keep(m->base + TOWN, (void *)town);
    g_trains = (void (*)(void *, uint32_t))so_hook_keep(m->base + TRAINS, (void *)trains);
    g_take_back = (void (*)(void *))so_hook_keep(m->base + TAKE_BACK, (void *)take_back);
    LOGI("patch", "when frames are long the town is drawn more often than it has its turn");
}
