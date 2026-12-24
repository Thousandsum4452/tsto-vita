// See work.h.
#include "work.h"
#include "log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { SLOW_US = 120000, LINES = 200, MORE_EVERY_MS = 2000 };     // from this on a frame is told; so many lines, then one in every 2 s

static pthread_t g_main;
static volatile bool g_known;
static struct { uint32_t times, us, kb; } g_work[WORK_KINDS];
static char g_file[80];

static bool on_main_thread(void) { return g_known && pthread_equal(pthread_self(), g_main); }
void work_main_thread(void) { g_main = pthread_self(); g_known = true; }
bool work_is_main_thread(void) { return on_main_thread(); }
uint64_t work_begin(void) { return plat_us(); }

void work_end(WorkKind kind, uint64_t begun, size_t bytes) {
    if (!on_main_thread()) return;
    g_work[kind].times++;
    g_work[kind].us += (uint32_t)(plat_us() - begun);
    g_work[kind].kb += (uint32_t)((bytes + 1023) >> 10);
}
void work_file(const char *path) {
    if (!on_main_thread()) return;
    size_t n = strlen(path);
    snprintf(g_file, sizeof g_file, "%s", n < sizeof g_file ? path : path + n - sizeof g_file + 1);
}

void work_frame(uint32_t took_us) {
    static const char *const names[WORK_KINDS] = { "files", "unpacking", "pictures", "sounds", "shaders", "road maps", "the town's turn", "drawing", "the wait for the screen" };
    static unsigned lines;
    static uint64_t told;
    if (took_us > SLOW_US && (lines < LINES || plat_ms() - told > MORE_EVERY_MS)) {
        told = plat_ms();
        char s[480];
        size_t n = 0;
        for (int i = 0; i < WORK_KINDS; i++) {
            if (!g_work[i].times) continue;
            if (i < WORK_TURN) n += (size_t)snprintf(s + n, sizeof s - n, "%s %u ms (%u, %u KB); ", names[i], g_work[i].us / 1000, g_work[i].times, g_work[i].kb);
            else if (g_work[i].us >= 10000) n += (size_t)snprintf(s + n, sizeof s - n, "%s %u ms; ", names[i], g_work[i].us / 1000);
        }
        s[n] = 0;
        // (files are read while unpacking, so those two overlap)
        LOGI("slow", "a frame of %u ms: %s%s%s%s", took_us / 1000, n ? s : "nothing that is counted", g_file[0] ? "the last file " : "", g_file,
             ++lines == LINES ? " (from now on one of these lines in every 2 s)" : "");
    }
    memset(g_work, 0, sizeof g_work);
    g_file[0] = 0;
}
