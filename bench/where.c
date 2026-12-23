// WHERE=1: where is the time going? Every 5 ms the main thread is stopped for a moment and its stack is written to
// DATA/where.bin, with the time. bench/where.py makes a list or a tree of functions from it. Written as it happens, so that a game
// that hangs can be looked at while it does. WHERE=others: not the main thread, but the busiest of all others.
#include "where.h"
#include "../src/loader/so_loader.h"
#include "../src/platform/platform.h"
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <ucontext.h>
#include <unistd.h>

enum { WORDS = 4096 };                           // one moment: milliseconds, pc, lr, sp, then the stack
static uint32_t g_moment[WORDS];
static volatile int g_full;
static int g_main, g_who;                        // threads: the main one, the one that is looked at
static bool g_others;
static int g_nowhere;                            // /dev/null: writing to it says whether memory is there

static void on_signal(int sig, siginfo_t *si, void *context) {
    (void)sig; (void)si;
    const ucontext_t *u = context;
    const uint32_t *sp = (const uint32_t *)(uintptr_t)u->uc_mcontext.arm_sp;
    if (g_full) return;
    g_moment[1] = u->uc_mcontext.arm_pc;
    g_moment[2] = u->uc_mcontext.arm_lr;
    g_moment[3] = u->uc_mcontext.arm_sp;
    int k = 4;
    for (; k < WORDS; k++) {                     // up to the end of its stack
        if ((k == 4 || !((uintptr_t)sp & 4095)) && write(g_nowhere, sp, 4) != 4) break;
        g_moment[k] = *sp++;
    }
    for (; k < WORDS; k++) g_moment[k] = 0;
    __atomic_store_n(&g_full, 1, __ATOMIC_RELEASE);
}

// The thread that has worked most since the last time, the main one and this one aside
static int busiest(void) {
    static struct { int id; unsigned long ticks; } had[512];
    int me = (int)syscall(SYS_gettid), best = 0;
    unsigned long most = 0;
    DIR *d = opendir("/proc/self/task");
    for (struct dirent *e; d && (e = readdir(d));) {
        int id = atoi(e->d_name);
        char path[64], s[512] = "";
        if (id <= 0 || id == me || id == g_main) continue;
        snprintf(path, sizeof path, "/proc/self/task/%d/stat", id);
        int f = open(path, O_RDONLY);
        if (f < 0) continue;
        if (read(f, s, sizeof s - 1) < 0) s[0] = 0;
        close(f);
        unsigned long user = 0, sys = 0;
        const char *after = strrchr(s, ')');
        if (!after || sscanf(after + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %lu %lu", &user, &sys) != 2) continue;
        int i = 0;
        while (i < 511 && had[i].id && had[i].id != id) i++;
        if (had[i].id == id && user + sys - had[i].ticks > most) { most = user + sys - had[i].ticks; best = id; }
        had[i].id = id;
        had[i].ticks = user + sys;
    }
    if (d) closedir(d);
    return best;
}

static void *watcher(void *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return NULL;
    char head[WORDS] = "";                       // where the libraries are; the program itself: the address of where_start
    int n = snprintf(head, sizeof head, "main %x\n", (unsigned)(uintptr_t)where_start);
    for (const SoModule *m = so_modules(); m; m = m->next) n += snprintf(head + n, sizeof head - (size_t)n, "%s %x\n", m->name, (unsigned)m->base);
    char line[400];
    FILE *maps = fopen("/proc/self/maps", "r");
    while (maps && fgets(line, sizeof line, maps))
        if (strstr(line, "libc.so") && strstr(line, " 00000000 ")) n += snprintf(head + n, sizeof head - (size_t)n, "libc %x\n", (unsigned)strtoul(line, NULL, 16));
    if (maps) fclose(maps);
    fwrite(head, 1, sizeof head, f);
    int round = 0;
    for (uint64_t from = plat_ms();;) {
        g_moment[0] = (uint32_t)(plat_ms() - from);
        if (g_others && round++ % 16 == 0) g_who = busiest();
        if (g_who) syscall(SYS_tgkill, getpid(), g_who, SIGALRM);
        usleep(5000);
        if (!__atomic_load_n(&g_full, __ATOMIC_ACQUIRE)) continue;
        fwrite(g_moment, 4, WORDS, f);
        fflush(f);
        g_full = 0;
    }
}

void where_start(const char *path) {             // from the main thread, once the game's library is loaded
    const char *which = getenv("WHERE");
    g_others = which && !strcmp(which, "others");
    g_main = g_who = (int)syscall(SYS_gettid);
    g_nowhere = open("/dev/null", O_WRONLY);
    struct sigaction a = { .sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_RESTART };
    sigaction(SIGALRM, &a, NULL);
    pthread_t t;
    pthread_create(&t, NULL, watcher, (void *)path);
}
