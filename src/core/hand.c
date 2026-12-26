// A second hand for the thread that draws.
//
// While the map moves, new pictures come all the time. To copy them into the graphics' memory and to make the small ones large (small.c) took a Vita 15 of 53 ms in such a frame, all by
// the thread that has the game's own work to do as well, while two cores had little to do (up to 0.4.6). None of it has to be ready before the graphics begin with the picture, at the end
// of the frame. So it goes to a thread of its own, which comes right after the one that draws in who gets a core.
#include "hand.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <string.h>

enum { JOBS = 512, STACK = 64 << 10, KINDS = 4 };
typedef void (*Work)(const void *args);
typedef struct { Work work; uint32_t weight, us; uint8_t args[HAND_ARGS] __attribute__((aligned(8))); } Job;
static Job g_job[JOBS];
static unsigned g_put, g_done;
static uint32_t g_left_us;
static struct { Work work; float us; } g_kind[KINDS];                        // us for a thousand of its weight, on average
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_more = PTHREAD_COND_INITIALIZER, g_less = PTHREAD_COND_INITIALIZER;
static bool g_asked, g_runs, g_waits;
static uint64_t g_busy_us, g_waited_us;
static unsigned g_counted;

static void *work(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HAND);
    pthread_mutex_lock(&g_lock);
    for (;;) {
        while (g_put == g_done) pthread_cond_wait(&g_more, &g_lock);
        Job *j = &g_job[g_done % JOBS];
        pthread_mutex_unlock(&g_lock);
        const uint64_t begun = plat_us();
        j->work(j->args);
        const uint64_t us = plat_us() - begun;
        pthread_mutex_lock(&g_lock);
        for (int i = 0; j->weight && i < KINDS; i++) if (g_kind[i].work == j->work) { g_kind[i].us += ((float)us * 1000 / (float)j->weight - g_kind[i].us) / 16; break; }
        g_left_us -= j->us;
        g_done++;
        g_busy_us += us;
        if (g_waits) pthread_cond_signal(&g_less);
    }
    return NULL;
}
static bool runs(void) {
    if (g_asked) return g_runs;
    g_asked = true;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, STACK);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    g_runs = pthread_create(&t, &a, work, NULL) == 0;
    pthread_attr_destroy(&a);
    return g_runs;
}
static void wait_for(unsigned most) {            // (under the lock) until no more than these are left
    if (g_put - g_done <= most) return;
    const uint64_t begun = plat_us();
    g_waits = true;
    while (g_put - g_done > most) pthread_cond_wait(&g_less, &g_lock);
    g_waits = false;
    g_waited_us += plat_us() - begun;
}
static uint32_t will_take(Work work, uint32_t weight) {
    enum { USUAL_US = 40 };                      // (before the first one was measured)
    for (int i = 0; weight && i < KINDS; i++) {
        if (!g_kind[i].work) { g_kind[i].work = work; g_kind[i].us = USUAL_US; }
        if (g_kind[i].work == work) return (uint32_t)(g_kind[i].us * (float)weight / 1000);
    }
    return 0;
}
uint32_t hand_left_us(void) {
    pthread_mutex_lock(&g_lock);
    const uint32_t us = g_left_us;
    pthread_mutex_unlock(&g_lock);
    return us;
}
void hand_do(void (*what)(const void *args), const void *args, size_t n, uint32_t weight) {
    if (n > HAND_ARGS || !runs()) { hand_wait(); what(args); return; }
    pthread_mutex_lock(&g_lock);
    wait_for(JOBS - 1);
    Job *j = &g_job[g_put % JOBS];
    j->work = what;
    j->weight = weight;
    j->us = will_take(what, weight);
    g_left_us += j->us;
    memcpy(j->args, args, n);
    g_put++;
    g_counted++;
    pthread_cond_signal(&g_more);
    pthread_mutex_unlock(&g_lock);
}
void hand_wait(void) {
    if (!g_runs) return;
    pthread_mutex_lock(&g_lock);
    wait_for(0);
    pthread_mutex_unlock(&g_lock);
}
HandCount hand_count(void) {
    pthread_mutex_lock(&g_lock);
    const HandCount c = { g_counted, (unsigned)(g_busy_us / 1000), (unsigned)(g_waited_us / 1000) };
    g_counted = 0;
    g_busy_us = g_waited_us = 0;
    pthread_mutex_unlock(&g_lock);
    return c;
}
