// See show.h. The first half of it is in batch.c: a frame of the game is written down there instead of drawn. (Begun by Thousandsum4452's "engine step 1".)
//
// The game's thread needs 40 ms and more for a frame in a big town. So the map jumped 20 times a second, however quick the drawing was. Here a second thread draws the last frame that
// was written down, over and over, and lets the map glide from where it is to be seen to where the game has it now, in the time that the game takes for a frame. People and
// animations go on as often as before.
//
// Two threads call the graphics, one at a time: batch_lock(). The game's thread is never more than one frame ahead of what is shown.
#include "show.h"
#include "batch.h"
#include "seen.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <vitaGL.h>

enum { STACK = 256 << 10, LEAST_US = 8000, MOST_US = 120000, LATE_US = 18500, LOOKS = 60, AGAIN = 600 };
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;                   // of what is in g; never taken while somebody waits for the graphics
static pthread_cond_t g_change = PTHREAD_COND_INITIALIZER;
static struct {
    bool asked, there;                           // the thread
    bool on, stop;                               // it shows; it is to rest
    bool rests;                                  // it does
    unsigned given, seen;                        // the frames that were handed over, and the last one that was shown
    unsigned every;                              // shown for so many of the screen's pictures
    bool steady;
    bool has_town;
    float to[16], from[16];                      // what brings the frame that is shown to where it is to be seen: now, and when it came
    uint64_t came_us, glide_us;
} g;
static ShowCount g_count;
static unsigned g_pictures;
static uint64_t g_last_us, g_not_before;
static unsigned g_in_a_row;                      // frames that couldn't be written down

// So far there has to be something in the picture, up to its edges: the frame goes a little beyond them (BATCH_REACH)
static void stay_covered(float *to) {
    const float least = 1 / BATCH_REACH + 0.001f;
    for (int i = 0; i < 2; i++) {
        float *size = &to[i * 5], *away = &to[i * 4 + 3];
        if (*size < least) *size = least;
        const float most = *size * BATCH_REACH - 1;
        *away = *away > most ? most : *away < -most ? -most : *away;
    }
}
static bool glide(uint64_t now) {                // (under g_lock) false: it has arrived
    const float t = !g.has_town || now >= g.came_us + g.glide_us ? 1 : (float)(now - g.came_us) / (float)g.glide_us;
    for (int i = 0; i < 16; i++) g.to[i] = g.from[i] + (SEEN_AS_IT_IS[i] - g.from[i]) * t;
    return t < 1;
}
// The screen's 60 a second are more than the graphics can do: then every second one, for a while
static void watch_time(uint64_t now) {
    static uint32_t us, n, slow;
    const uint64_t since = now - g_last_us;
    g_last_us = now;
    if (since > 200000) return;
    if (since > LATE_US * g.every) g_count.late++;
    if (since / 1000 > g_count.longest_ms) g_count.longest_ms = (unsigned)(since / 1000);
    if (g.steady) { g.every = 2; return; }
    if (g.every == 2) { if (++slow > AGAIN) { slow = us = n = 0; g.every = 1; } return; }
    us += (uint32_t)since;
    if (++n < LOOKS) return;
    if (us > LATE_US * LOOKS) { g.every = 2; slow = 0; }
    us = n = 0;
}
static void *shows(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_DRAWS);
    bool still = false;
    pthread_mutex_lock(&g_lock);
    for (;;) {
        if (g.stop || !g.on) {
            g.rests = true;
            pthread_cond_broadcast(&g_change);
            while (g.stop || !g.on) pthread_cond_wait(&g_change, &g_lock);
            g.rests = false;
            still = false;
        }
        // Nothing is new, and the map stands still: the picture on the screen is right
        if (still && g.given == g.seen) { pthread_cond_wait(&g_change, &g_lock); continue; }
        const unsigned screens = g.every;
        pthread_mutex_unlock(&g_lock);
        for (unsigned i = 0; i < screens; i++) plat_wait_for_screen();
        batch_lock();                            // (a frame is handed over under it as well: so `to` belongs to the one that is drawn)
        pthread_mutex_lock(&g_lock);
        still = !glide(plat_us());
        float to[16];
        memcpy(to, g.to, sizeof to);
        const bool stop = g.stop;
        const unsigned given = g.given;
        pthread_mutex_unlock(&g_lock);
        const bool drawn = !stop && batch_show(to);
        if (drawn) { eglSwapInterval(0, 1); vglSwapBuffers(GL_FALSE); }
        batch_unlock();
        pthread_mutex_lock(&g_lock);
        if (drawn) {
            g_count.shown++;
            __atomic_add_fetch(&g_pictures, 1, __ATOMIC_RELAXED);
            watch_time(plat_us());
        } else still = true;
        if (g.seen != given) { g.seen = given; pthread_cond_broadcast(&g_change); }
    }
    return NULL;
}
static bool there(void) {
    if (g.asked) return g.there;
    g.asked = true;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    g.there = pthread_create(&t, &a, shows, NULL) == 0;
    pthread_attr_destroy(&a);
    return g.there;
}

bool show_is_on(void) { return g.on; }
bool show_can(void) { return plat_us() >= g_not_before; }
bool show_starts(bool steady) {
    g.steady = steady;
    if (g.on) return true;
    if (!there() || !batch_split(true)) return false;
    pthread_mutex_lock(&g_lock);
    g.on = true;
    g.stop = g.has_town = false;
    g.seen = g.given;
    g.every = steady ? 2 : 1;
    memcpy(g.to, SEEN_AS_IT_IS, sizeof g.to);
    memcpy(g.from, SEEN_AS_IT_IS, sizeof g.from);
    g_last_us = plat_us();
    pthread_cond_broadcast(&g_change);
    pthread_mutex_unlock(&g_lock);
    LOGI("show", "the map is shown by a thread of its own from here on");
    return true;
}
void show_begin_frame(void) { if (g.on) batch_write(); }
bool show_end_frame(void) {
    if (!g.on) return false;
    float before[16], at[16];
    if (batch_is_written()) {                    // the frame before this one has to be seen first: the game is never further ahead
        const uint64_t begun = plat_us();
        pthread_mutex_lock(&g_lock);
        while (g.given != g.seen) pthread_cond_wait(&g_change, &g_lock);
        pthread_mutex_unlock(&g_lock);
        g_count.waited_ms += (unsigned)((plat_us() - begun) / 1000);
    }
    // Where it is to be seen just now, and where the game has it now
    if (!batch_written()) {
        g_count.direct++;
        g_count.why = batch_why_not_written();
        // Something is there that can't be written down, frame after frame: the usual way is quicker then
        enum { IN_A_ROW = 20, REST_US = 10000000 };
        if (++g_in_a_row >= IN_A_ROW) { g_in_a_row = 0; g_not_before = plat_us() + REST_US; }
        return false;
    }
    g_in_a_row = 0;
    const bool had = batch_town_at(before);      // (still the one before)
    batch_hand_over_kept();
    const bool has = batch_town_at(at);
    pthread_mutex_lock(&g_lock);
    const uint64_t now = plat_us();
    glide(now);
    memcpy(g.from, SEEN_AS_IT_IS, sizeof g.from);
    if (had && has && g.has_town) {
        float seen[16], start[16];
        seen_both(seen, g.to, before);
        if (seen_from_old_to_new(start, seen, at) && seen_only_moved(start)) { stay_covered(start); memcpy(g.from, start, sizeof start); }
    }
    g.has_town = has;
    const uint64_t took = now - g.came_us;       // as long as the game takes for a frame
    g.came_us = now;
    g.glide_us = took < LEAST_US ? LEAST_US : took > MOST_US ? MOST_US : took;
    g.given++;
    g_count.frames++;
    pthread_cond_broadcast(&g_change);
    pthread_mutex_unlock(&g_lock);
    batch_unlock();
    return true;
}
void show_was_shown(void) {                      // (the graphics were the game's until now)
    if (!g.on) return;
    pthread_mutex_lock(&g_lock);
    g.has_town = false;
    memcpy(g.to, SEEN_AS_IT_IS, sizeof g.to);
    __atomic_add_fetch(&g_pictures, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&g_lock);
    batch_end_direct();
}
void show_stops(void) {
    if (!g.on) return;
    pthread_mutex_lock(&g_lock);
    g.stop = true;
    pthread_cond_broadcast(&g_change);
    while (!g.rests) pthread_cond_wait(&g_change, &g_lock);
    g.on = false;
    pthread_mutex_unlock(&g_lock);
    // The graphics may have anything set now: an empty frame that is drawn as usual sets all of it as the game has it
    if (batch_write()) { batch_draw_directly("the end of it"); batch_written(); batch_end_direct(); }
    batch_split(false);
    LOGI("show", "the game shows its frames by itself again");
}
ShowCount show_count(void) {
    pthread_mutex_lock(&g_lock);
    const ShowCount c = g_count;
    g_count = (ShowCount){ 0 };
    pthread_mutex_unlock(&g_lock);
    return c;
}
unsigned show_pictures(void) { return __atomic_load_n(&g_pictures, __ATOMIC_RELAXED); }
