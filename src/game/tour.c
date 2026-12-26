// The speed test: a minute over the town, always the same way.
//
// Whether a build is faster than the one before was a matter of how it felt, or of what somebody happened to do before he sent his log. This flies over the same streets at the same speed
// each time: standing, moving in four directions, and zoomed out. What counts is written to the log, so two builds, or two settings, can be compared.
#include "tour.h"
#include "faraway.h"
#include "pictures.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef enum { STANDING, MOVING, ZOOMED_OUT, NOT_COUNTED, KINDS = NOT_COUNTED } Kind;
typedef struct { float seconds, x, y; bool far; Kind kind; } Leg;            // x and y: parts of the screen's width a second
static const Leg g_legs[] = {
    { 5, 0, 0, false, NOT_COUNTED }, { 2, 0, 0, false, NOT_COUNTED },        // from wherever it was to the middle of the town
    { 6, 0, 0, false, STANDING }, { 9, 0.45f, 0, false, MOVING }, { 9, 0, 0.45f, false, MOVING }, { 4, 0, 0, false, STANDING }, { 9, -0.45f, 0, false, MOVING }, { 9, 0, -0.45f, false, MOVING },
    { 2.5f, 0, 0, true, NOT_COUNTED }, { 7, 0.3f, 0.2f, true, ZOOMED_OUT }, { 7, -0.3f, -0.2f, true, ZOOMED_OUT }, { 2, 0, 0, false, NOT_COUNTED } };
enum { LEGS = sizeof g_legs / sizeof *g_legs, SAYS_MS = 15000, STEPS = 64, STEP_MS = 4 };
typedef struct { unsigned frames, late, stops, step[STEPS]; float ms, longest; } Count;                     // late: over 50 ms; stops: over 150. step: how many took so many times STEP_MS
static struct { bool wanted, on; int leg; uint64_t leg_us, last_us; Count c[KINDS]; } g_t;
static uint64_t g_over_ms;
static char g_says[80], g_result[40];

void tour_start(void) { g_t.wanted = true; }
bool tour_on(void) { return g_t.on || g_t.wanted; }
const char *tour_result(void) { return g_result; }

static float fps(const Count *c) { return c->ms > 0 ? (float)c->frames * 1000 / c->ms : 0; }
static int slowest(const Count *c) {             // one frame in a hundred takes longer than this
    unsigned left = c->frames / 100 + 1;
    for (int i = STEPS; i-- > 0; ) { if (c->step[i] >= left) return (i + 1) * STEP_MS; left -= c->step[i]; }
    return 0;
}
static void tell(void) {
    static const char *const names[KINDS] = { "standing", "moving", "zoomed out" };
    LOGI("test", "speed test: a minute over the town");
    for (int i = 0; i < KINDS; i++) {
        const Count *c = &g_t.c[i];
        LOGI("test", "%s: %.1f fps in %u frames; one in a hundred over %d ms, the longest %.0f ms; %u over 50 ms, %u over 150 ms", names[i], (double)fps(c), c->frames, slowest(c), (double)c->longest, c->late, c->stops);
    }
    const float a = fps(&g_t.c[STANDING]), b = fps(&g_t.c[MOVING]), c = fps(&g_t.c[ZOOMED_OUT]);
    snprintf(g_result, sizeof g_result, "%.0f / %.0f / %.0f fps", (double)a, (double)b, (double)c);
    snprintf(g_says, sizeof g_says, "Standing %.0f, moving %.0f, far away %.0f fps", (double)a, (double)b, (double)c);
    g_over_ms = plat_ms();
}
void tour_stop(void) {
    if (g_t.on) LOGI("test", "speed test: stopped");
    g_t.on = g_t.wanted = false;
}
const char *tour_says(void) {
    static char now[40];
    if (!g_t.on) return g_over_ms && plat_ms() - g_over_ms < SAYS_MS ? g_says : NULL;
    float left = 0;
    for (int i = g_t.leg; i < LEGS; i++) left += g_legs[i].seconds;
    left -= (float)(plat_us() - g_t.leg_us) * 1e-6f;
    snprintf(now, sizeof now, "Stop the speed test (%d s)", left > 0 ? (int)left + 1 : 1);
    return now;
}
static void middle(TourStep *s) {                // where most buildings are
    FarawayAll all;
    if (!faraway_all(&all) || !all.n) return;
    s->to_place = true;
    for (int i = 0; i < all.n; i++) { s->place_x += all.stand[i].x / (float)all.n; s->place_z += all.stand[i].z / (float)all.n; }
}
bool tour_frame(int width, TourStep *s) {
    *s = (TourStep){ 0 };
    const uint64_t now = plat_us();
    if (g_t.wanted) {
        memset(&g_t, 0, sizeof g_t);
        g_t.on = true;
        g_t.leg_us = g_t.last_us = now;
        g_over_ms = 0;
        return true;
    }
    if (!g_t.on) return false;
    const float ms = (float)(now - g_t.last_us) * 1e-3f, seconds = fminf(ms * 1e-3f, 0.1f);
    g_t.last_us = now;
    const Leg *l = &g_legs[g_t.leg];
    if (l->kind < KINDS) {
        Count *c = &g_t.c[l->kind];
        const int step = (int)(ms / STEP_MS);
        c->frames++;
        c->ms += ms;
        c->longest = fmaxf(c->longest, ms);
        c->late += ms > 50;
        c->stops += ms > 150;
        c->step[step < STEPS ? step : STEPS - 1]++;
    }
    if ((float)(now - g_t.leg_us) * 1e-6f >= l->seconds) {
        g_t.leg_us = now;
        if (++g_t.leg == LEGS) { g_t.on = false; tell(); return false; }
        l = &g_legs[g_t.leg];
    }
    s->x = l->x * (float)width * seconds;
    s->y = l->y * (float)width * seconds;
    s->far = l->far;
    if (!g_t.leg) middle(s);
    return true;
}
