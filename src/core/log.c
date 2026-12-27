#include "log.h"
#include "fmt.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>

// Lines go into memory; a thread of the log's own writes them to the card ten times a second. (Up to 0.2.5 whoever
// logged a line also wrote it out, and the game logs on the thread that draws: a frame lost each time.) Closing the
// app with the PS button ends it without a word, so at most a tenth of a second is missing then; a crash and every
// other way out writes the rest itself (log_flush()).
enum { ROOM = 128 * 1024, EVERY_MS = 100 };
static FILE *g_file;
static int g_level = LOG_INFO;
static uint64_t g_t0;
static char g_text[2][ROOM];                     // one is filled while the other one is written
static int g_filling;
static size_t g_used;
static unsigned g_lost;                          // lines that found no room
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;       // for the text
static pthread_mutex_t g_file_lock = PTHREAD_MUTEX_INITIALIZER;  // for the file; taken before g_lock

// The logs of the starts before are kept, numbered: log-2.txt is the one before this one, log-10.txt the oldest. (What went wrong is often only seen
// some starts later.) One that ends with this line was closed by the app itself; without it: a crash, a freeze, or closed with the PS button
#define ENDED "(closed normally)"
enum { LOGS = 10 };

static void keep_older(const char *path) {
    char from[300], to[300];
    const char *dot = strrchr(path, '.');
    if (!dot) dot = path + strlen(path);
    const int stem = (int)(dot - path);
    FILE *f = fopen(path, "rb");
    if (!f) return;
    fclose(f);
    snprintf(to, sizeof to, "%.*s-%d%s", stem, path, LOGS, dot);
    remove(to);
    for (int i = LOGS - 1; i >= 2; i--) {
        snprintf(from, sizeof from, "%.*s-%d%s", stem, path, i, dot);
        snprintf(to, sizeof to, "%.*s-%d%s", stem, path, i + 1, dot);
        rename(from, to);
    }
    snprintf(to, sizeof to, "%.*s-2%s", stem, path, dot);
    rename(path, to);
    // Up to 0.4.9 only a start that went wrong was kept, as log-previous.txt: it was before the one just moved
    snprintf(from, sizeof from, "%.*s-previous%s", stem, path, dot);
    snprintf(to, sizeof to, "%.*s-3%s", stem, path, dot);
    if ((f = fopen(to, "rb")) != NULL) { fclose(f); remove(from); } else rename(from, to);
}

static void write_out(void) {
    pthread_mutex_lock(&g_file_lock);
    pthread_mutex_lock(&g_lock);
    const char *text = g_text[g_filling];
    size_t n = g_used;
    unsigned lost = g_lost;
    if (n) { g_filling = !g_filling; g_used = 0; g_lost = 0; }
    pthread_mutex_unlock(&g_lock);
    if (n && g_file) {
        fwrite(text, 1, n, g_file);
        if (lost) fprintf(g_file, "(%u lines were lost here: too many at once)\n", lost);
        fflush(g_file);
    }
    pthread_mutex_unlock(&g_file_lock);
}

static void *writer(void *u) {
    (void)u;
    plat_thread_is(THREAD_HELPS);
    for (;;) {
        plat_sleep_ms(EVERY_MS);
        if (__atomic_load_n(&g_used, __ATOMIC_RELAXED)) write_out();
    }
    return NULL;
}

void log_init(const char *path) {
    g_t0 = plat_ms();
    if (!path) return;
    keep_older(path);
    g_file = fopen(path, "w");
    if (!g_file) return;
    setvbuf(g_file, NULL, _IOFBF, 16 * 1024);
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 64 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_create(&t, &a, writer, NULL);
    pthread_attr_destroy(&a);
}

void log_close(void) {
    write_out();
    pthread_mutex_lock(&g_file_lock);
    if (g_file) { fputs(ENDED "\n", g_file); fclose(g_file); g_file = NULL; }
    pthread_mutex_unlock(&g_file_lock);
}

void log_set_level(int level) { g_level = level; }
void log_flush(void) { write_out(); }

void log_vwrite(int level, const char *tag, const char *fmt, va_list ap) {
    if (level < g_level) return;
    static const char lv[] = "DIWE";
    char line[1200];
    uint64_t t = plat_ms() - g_t0;
    int n = snprintf(line, sizeof line, "%6llu.%03llu %c [%s] ", (unsigned long long)(t / 1000), (unsigned long long)(t % 1000),
                     lv[level & 3], tag ? tag : "-");
    if (n < 0) n = 0;
    char fixed[512];
    vsnprintf(line + n, sizeof line - (size_t)n, fmt_printf(fmt, fixed, sizeof fixed), ap);
    size_t len = strlen(line);
    while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) len--;
    if (len == sizeof line - 1) len--;
    line[len++] = '\n';
    pthread_mutex_lock(&g_lock);
    if (g_file) {
        if (g_used + len <= ROOM) { memcpy(g_text[g_filling] + g_used, line, len); g_used += len; }
        else g_lost++;
    }
    if (plat_is_bench() || !g_file) fwrite(line, 1, len, stderr);
    pthread_mutex_unlock(&g_lock);
}

void log_write(int level, const char *tag, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    log_vwrite(level, tag, fmt, ap);
    va_end(ap);
}
