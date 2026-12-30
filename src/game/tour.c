// The speed test: a minute through the busiest parts of the town.
//
// Whether a build is faster than the one before was a matter of how it felt, or of what somebody happened to do before sending a log. This goes the same way each time: to where
// the most buildings stand, then from one crowded part of the town to the next as fast as one would scroll there, standing in between, and at the end zoomed
// out. (It moves from the start on: with thirteen seconds of standing first, everybody thought it was stuck and pressed something.) What counts is written to the log, so two builds, or two settings, can be compared.
#include "tour.h"
#include "faraway.h"
#include "pictures.h"
#include "../core/log.h"
#include "../gfx/show.h"
#include "../platform/platform.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum { STANDING, MOVING, ZOOMED_OUT, NOT_COUNTED, KINDS = NOT_COUNTED } Kind;
typedef struct { float seconds; bool moving, far; Kind kind; } Leg;
static const Leg g_legs[] = {
    { 3, false, false, NOT_COUNTED },                                        // from wherever it was to the busiest place
    { 18, true, false, MOVING }, { 7, false, false, STANDING }, { 18, true, false, MOVING }, { 5, false, false, STANDING },
    { 2.5f, false, true, NOT_COUNTED }, { 14, true, true, ZOOMED_OUT }, { 2, false, false, NOT_COUNTED } };
enum { LEGS = sizeof g_legs / sizeof *g_legs, SAYS_MS = 15000, STEPS = 64, STEP_MS = 4, PLACES = 5, GRID = 10 };
#define SPEED 0.8f                               // screen widths a second: a stick held nearly all the way
typedef struct { unsigned frames, map, late, stops, step[STEPS]; float ms, longest; } Count;                     // late: over 50 ms; stops: over 150. step: how many took so many times STEP_MS
                                                 // map: pictures of the map, with "Smooth map" (gfx/show.c)
static struct { bool wanted, on; int leg, places, next; float x[PLACES], z[PLACES]; uint64_t start_us, leg_us, last_us; unsigned maps; Count c[KINDS]; } g_t;
static uint64_t g_over_ms;
static char g_says[80], g_result[40];

void tour_start(void) { g_t.wanted = true; }
bool tour_on(void) { return g_t.on || g_t.wanted; }
const char *tour_result(void) { return g_result; }

static float fps(const Count *c) { return c->ms > 0 ? (float)c->frames * 1000 / c->ms : 0; }
static float map(const Count *c) { return c->ms > 0 ? (float)c->map * 1000 / c->ms : 0; }
static int slowest(const Count *c) {             // one frame in a hundred takes longer than this
    unsigned left = c->frames / 100 + 1;
    for (int i = STEPS; i-- > 0; ) { if (c->step[i] >= left) return (i + 1) * STEP_MS; left -= c->step[i]; }
    return 0;
}
static void tell(void) {
    static const char *const names[KINDS] = { "standing", "moving", "zoomed out" };
    LOGI("test", "speed test: a minute through the busiest %d parts of the town", g_t.places);
    for (int i = 0; i < KINDS; i++) {
        const Count *c = &g_t.c[i];
        LOGI("test", "%s: %.1f fps in %u frames; one in a hundred over %d ms, the longest %.0f ms; %u over 50 ms, %u over 150 ms", names[i], (double)fps(c), c->frames, slowest(c), (double)c->longest, c->late, c->stops);
        if (c->map) LOGI("test", "%s: the map was shown %.1f times a second", names[i], (double)map(c));
    }
    const float a = fps(&g_t.c[STANDING]), b = fps(&g_t.c[MOVING]), c = fps(&g_t.c[ZOOMED_OUT]);
    if (g_t.c[MOVING].map) {
        const float ma = map(&g_t.c[STANDING]), mb = map(&g_t.c[MOVING]), mc = map(&g_t.c[ZOOMED_OUT]);
        snprintf(g_result, sizeof g_result, "map %.0f / %.0f / %.0f", (double)ma, (double)mb, (double)mc);
        snprintf(g_says, sizeof g_says, "Map: standing %.0f, moving %.0f, far %.0f. Town: %.0f, %.0f, %.0f", (double)ma, (double)mb, (double)mc, (double)a, (double)b, (double)c);
    } else {
        snprintf(g_result, sizeof g_result, "%.0f / %.0f / %.0f fps", (double)a, (double)b, (double)c);
        snprintf(g_says, sizeof g_says, "Standing %.0f, moving %.0f, far away %.0f fps", (double)a, (double)b, (double)c);
    }
    g_over_ms = plat_ms();
}
void tour_stop(const char *why) {
    LOGI("test", "speed test: stopped after %.0f s, %s", g_t.on ? (double)(plat_us() - g_t.start_us) * 1e-6 : 0, why);
    snprintf(g_says, sizeof g_says, "Speed test stopped: %s", why);
    g_over_ms = plat_ms();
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
// The busiest parts of the town: the ground is cut into squares, and those with the most buildings in and around them are taken, no two
// next to each other. They are gone through from the busiest on, each time to the nearest one left
static void find_places(void) {
    FarawayAll all;
    g_t.places = 0;
    if (!faraway_all(&all) || all.n < 1) return;
    float low_x = all.stand[0].x, high_x = low_x, low_z = all.stand[0].z, high_z = low_z;
    for (int i = 1; i < all.n; i++) {
        low_x = fminf(low_x, all.stand[i].x); high_x = fmaxf(high_x, all.stand[i].x);
        low_z = fminf(low_z, all.stand[i].z); high_z = fmaxf(high_z, all.stand[i].z);
    }
    const float side = fmaxf(fmaxf(high_x - low_x, high_z - low_z) / GRID, 1);
    int many[GRID][GRID] = { 0 };
    float x[GRID][GRID] = { 0 }, z[GRID][GRID] = { 0 };
    for (int i = 0; i < all.n; i++) {
        int a = (int)((all.stand[i].x - low_x) / side), b = (int)((all.stand[i].z - low_z) / side);
        a = a < 0 ? 0 : a >= GRID ? GRID - 1 : a;
        b = b < 0 ? 0 : b >= GRID ? GRID - 1 : b;
        many[a][b]++; x[a][b] += all.stand[i].x; z[a][b] += all.stand[i].z;
    }
    int at_a[PLACES], at_b[PLACES];
    while (g_t.places < PLACES) {
        int best = 0, best_a = 0, best_b = 0;
        for (int a = 0; a < GRID; a++) for (int b = 0; b < GRID; b++) {
            bool near = !many[a][b];
            for (int k = 0; k < g_t.places; k++) near |= abs(a - at_a[k]) <= 1 && abs(b - at_b[k]) <= 1;
            if (near) continue;
            int weight = many[a][b];
            for (int u = a - 1; u <= a + 1; u++) for (int v = b - 1; v <= b + 1; v++) if (u >= 0 && u < GRID && v >= 0 && v < GRID) weight += many[u][v];
            if (weight > best) { best = weight; best_a = a; best_b = b; }
        }
        if (!best) break;
        at_a[g_t.places] = best_a; at_b[g_t.places] = best_b;
        g_t.x[g_t.places] = x[best_a][best_b] / (float)many[best_a][best_b];
        g_t.z[g_t.places] = z[best_a][best_b] / (float)many[best_a][best_b];
        g_t.places++;
    }
    for (int k = 1; k < g_t.places - 1; k++) {   // each time the nearest one left
        int near = k;
        for (int i = k + 1; i < g_t.places; i++)
            if (hypotf(g_t.x[i] - g_t.x[k - 1], g_t.z[i] - g_t.z[k - 1]) < hypotf(g_t.x[near] - g_t.x[k - 1], g_t.z[near] - g_t.z[k - 1])) near = i;
        const float was_x = g_t.x[k], was_z = g_t.z[k];
        g_t.x[k] = g_t.x[near]; g_t.z[k] = g_t.z[near]; g_t.x[near] = was_x; g_t.z[near] = was_z;
    }
}
void tour_arrived(void) { if (g_t.on && g_legs[g_t.leg].moving && g_t.places) g_t.next = (g_t.next + 1) % g_t.places; }
bool tour_frame(int width, TourStep *s) {
    *s = (TourStep){ 0 };
    const uint64_t now = plat_us();
    if (g_t.wanted) {
        memset(&g_t, 0, sizeof g_t);
        g_t.on = true;
        g_t.start_us = g_t.leg_us = g_t.last_us = now;
        g_t.maps = show_pictures();
        g_over_ms = 0;
        return true;
    }
    if (!g_t.on) return false;
    const float ms = (float)(now - g_t.last_us) * 1e-3f, seconds = fminf(ms * 1e-3f, 0.1f);
    g_t.last_us = now;
    const unsigned maps = show_pictures(), new_maps = maps - g_t.maps;
    g_t.maps = maps;
    const Leg *l = &g_legs[g_t.leg];
    if (l->kind < KINDS) {
        Count *c = &g_t.c[l->kind];
        const int step = (int)(ms / STEP_MS);
        c->frames++;
        c->map += new_maps;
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
    s->far = l->far;
    if (!g_t.places) {
        find_places();                           // (the town's buildings are known once it has been drawn)
        if (g_t.places) LOGI("test", "speed test: begins, %d busy parts", g_t.places);
        else if (g_t.leg) { tour_stop("the town's buildings aren't known yet"); return false; }
    }
    if (g_t.places) {
        s->to_place = true;
        s->most = !g_t.leg ? 0 : l->moving ? SPEED * (float)width * seconds : -1;
        if (s->most >= 0) { s->place_x = g_t.x[g_t.next]; s->place_z = g_t.z[g_t.next]; }
        else s->to_place = false;                // standing
    }
    return true;
}
