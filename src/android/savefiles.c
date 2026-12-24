// The game's own little files: its saves, a copy of its settings, a cookie that is never there.
//
// With every save, that is after everything one does in a town, the game looks for the same files again: is there an old save, a copy
// of it, more of it... On the Vita's memory card a look costs 5 to 10 ms, whatever the file, and there were 8 to 19 of them; the copy of the
// settings is read every two seconds. All that by the thread that draws. And the town itself is among them: 3 MB in a late game, a third
// of a second. Nobody but the game writes there while it runs. So here
//   - what was found once is remembered, until the game changes it: also that a file is not there;
//   - what the game writes goes to memory first, and a thread of our own brings it to the card, in the same order. The game can read
//     it at once. Should the app be killed in that moment, the game's copy is one save older: the town that counts is the server's (town.c).
#include "savefiles.h"
#include "bionic.h"
#include "readfile.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum { FILES = 64, WRITERS = 8, SMALL = 64 << 10, MOST_WAITING = 12 << 20 };

typedef struct {
    char *name;                                  // what follows .../app/files/
    SfState state;
    uint32_t size;
    int64_t when;                                // it was written in this run; 0: found on the card
    char *data;                                  // what is in it, if that is known and small
    int writers;                                 // so many are writing to it: nothing is certain
} Known;
static Known g_known[FILES];
typedef struct { char *path; FILE *f; bool in_memory; } Writer;              // f writes to memory (readfile.c), or to the card itself
static Writer g_writers[WRITERS];                // path NULL: a free place
typedef struct Task { struct Task *next; char *path, *data; size_t size; } Task;             // data NULL: the file goes
static Task *g_first, **g_last = &g_first;
static size_t g_waiting;                         // bytes to be written
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_more = PTHREAD_COND_INITIALIZER, g_done = PTHREAD_COND_INITIALIZER;

static const char *name_of(const char *host) {   // NULL: it isn't one of them
    static const char folder[] = "/app/files/";
    const char *at = strstr(host, folder);
    if (!at) return NULL;
    at += sizeof folder - 1;
    const char *slash = strchr(at, '/');
    return *at && (!slash || (slash == at + 4 && !memcmp(at, "save", 4) && slash[1] && !strchr(slash + 1, '/'))) ? at : NULL;
}
bool sf_is(const char *host) { return name_of(host) != NULL; }

// ---- what is known (with the lock) ---------------------------------------------------------------------------------------
static Known *find(const char *name, bool make) {
    Known *free_one = NULL;
    for (int i = 0; i < FILES; i++) {
        if (!g_known[i].name) { if (!free_one) free_one = &g_known[i]; }
        else if (!strcmp(g_known[i].name, name)) return &g_known[i];
    }
    if (!make || !free_one || !(free_one->name = strdup(name))) return NULL;
    return free_one;
}
static void know(const char *name, SfState state, uint32_t size, int64_t when, const char *data) {
    Known *k = find(name, state != SF_NOT_KNOWN);
    if (!k) return;
    free(k->data);
    k->data = NULL;
    k->state = k->writers ? SF_NOT_KNOWN : state;
    k->size = size;
    k->when = when;
    if (data && k->state == SF_THERE && size <= SMALL && (k->data = malloc(size ? size : 1))) memcpy(k->data, data, size);
}

// ---- the thread that writes -------------------------------------------------------------------------------------------------
static bool put(const Task *t) {
    int h = plat_open(t->path, true);
    bool ok = h >= 0;
    for (size_t at = 0; ok && at < t->size;) {
        const size_t n = t->size - at < (256u << 10) ? t->size - at : 256u << 10;
        ok = plat_write(h, t->data + at, n) == (int)n;
        at += n;
    }
    if (h >= 0) plat_close(h);
    return ok;
}
static void *write_all(void *u) {
    (void)u;
    plat_thread_is(THREAD_HELPS);
    for (;;) {
        pthread_mutex_lock(&g_lock);
        while (!g_first) pthread_cond_wait(&g_more, &g_lock);
        Task *t = g_first;                       // (it stays the first until it is done: sf_flush() waits for that)
        pthread_mutex_unlock(&g_lock);
        const bool ok = t->data ? put(t) : unlink(t->path) == 0 || errno == ENOENT;
        pthread_mutex_lock(&g_lock);
        static bool told;
        if (ok) told = false;
        else {
            if (!told) LOGE("file", "%s cannot be written (memory card full?)", t->path);
            told = true;
            know(name_of(t->path), SF_NOT_KNOWN, 0, 0, NULL);
        }
        g_waiting -= t->size;
        if (!(g_first = t->next)) g_last = &g_first;
        pthread_cond_broadcast(&g_done);
        pthread_mutex_unlock(&g_lock);
        free(t->path);
        heap_give(t->data);
        free(t);
    }
    return NULL;
}
static bool wait_until_done(unsigned ms) {       // with the lock
    struct timespec until;
    clock_gettime(CLOCK_REALTIME, &until);
    until.tv_sec += ms / 1000;
    until.tv_nsec += (long)(ms % 1000) * 1000000;
    if (until.tv_nsec >= 1000000000) { until.tv_sec++; until.tv_nsec -= 1000000000; }
    int e = 0;
    while (g_first && !e) e = pthread_cond_timedwait(&g_done, &g_lock, &until);
    return !g_first;
}
// data is given away, and so is path. false: it has to be done here and now
static bool hand_over(char *path, char *data, size_t size) {                 // with the lock
    static bool runs;
    if (!runs) {
        pthread_t t;
        pthread_attr_t a;
        pthread_attr_init(&a);
        pthread_attr_setstacksize(&a, 64 << 10);
        pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
        runs = pthread_create(&t, &a, write_all, NULL) == 0;
        pthread_attr_destroy(&a);
    }
    if (g_waiting && g_waiting + size > MOST_WAITING) wait_until_done(20000);
    Task *t = runs ? malloc(sizeof *t) : NULL;
    if (!t) return false;
    *t = (Task){ NULL, path, data, size };
    *g_last = t;
    g_last = &t->next;
    g_waiting += size;
    pthread_cond_signal(&g_more);
    return true;
}
static bool is_waiting(const char *host) {       // is there something to be written there, or in that folder?
    const size_t n = strlen(host);
    for (const Task *t = g_first; t; t = t->next) if (!strncmp(t->path, host, n) && (!t->path[n] || t->path[n] == '/')) return true;
    return false;
}

bool sf_flush(unsigned ms) {
    pthread_mutex_lock(&g_lock);
    const bool done = wait_until_done(ms);
    pthread_mutex_unlock(&g_lock);
    return done;
}
void sf_changed(const char *host) {
    const char *name = name_of(host);
    pthread_mutex_lock(&g_lock);
    if (g_first && is_waiting(host)) wait_until_done(20000);
    if (name) know(name, SF_NOT_KNOWN, 0, 0, NULL);
    pthread_mutex_unlock(&g_lock);
}

void sf_leave(const char *host) {
    sf_changed(host);
    pthread_mutex_lock(&g_lock);
    Known *k = find(name_of(host), true);
    if (k) k->writers = 1 << 20;
    pthread_mutex_unlock(&g_lock);
}

// ---- the game's side ----------------------------------------------------------------------------------------------------------
SfState sf_ask(const char *host, uint64_t *size, int64_t *when) {
    const char *name = name_of(host);
    if (!name) return SF_NOT_KNOWN;
    pthread_mutex_lock(&g_lock);
    const Known *k = find(name, false);
    const SfState s = k ? k->state : SF_NOT_KNOWN;
    if (s == SF_THERE) { *size = k->size; *when = k->when; }
    pthread_mutex_unlock(&g_lock);
    return s;
}

static FILE *open_to_read(const char *host, const char *name) {
    pthread_mutex_lock(&g_lock);
    const Known *k = find(name, false);
    if (k && k->state == SF_MISSING) { pthread_mutex_unlock(&g_lock); errno = ENOENT; return NULL; }
    if (k && k->state == SF_THERE && k->data) {
        const uint32_t size = k->size;
        char *copy = heap_take(size ? size : 1);
        if (copy) memcpy(copy, k->data, size);
        pthread_mutex_unlock(&g_lock);
        return copy ? rf_open_memory(copy, size, true) : NULL;
    }
    if (g_first && is_waiting(host)) wait_until_done(20000);                 // (a big one: from the card then)
    const bool there = k && k->state == SF_THERE;
    const uint32_t known_size = there ? k->size : 0;
    pthread_mutex_unlock(&g_lock);
    if (there) return rf_open_later(host, known_size);

    FILE *f = rf_open(host);
    char *data = NULL;
    long size = -1;
    if (f) {
        rf_seek(f, 0, SEEK_END);
        size = rf_tell(f);
        rf_seek(f, 0, SEEK_SET);
        if (size <= SMALL && (data = malloc(size ? (size_t)size : 1)) && rf_read(f, data, (size_t)size) != (size_t)size) { free(data); data = NULL; size = -1; }
        rf_seek(f, 0, SEEK_SET);
    }
    pthread_mutex_lock(&g_lock);
    if (!f) know(name, SF_MISSING, 0, 0, NULL);
    else if (size >= 0) know(name, SF_THERE, (uint32_t)size, 0, data);
    pthread_mutex_unlock(&g_lock);
    if (f && data) { rf_close(f); return rf_open_memory(data, (size_t)size, true); }
    if (!f) errno = ENOENT;
    return f;
}

FILE *sf_open(const char *host, const char *mode) {
    const char *name = name_of(host);
    if (mode[0] == 'r' && !strchr(mode, '+')) return open_to_read(host, name);
    const bool in_memory = mode[0] == 'w';
    if (!in_memory) sf_changed(host);
    pthread_mutex_lock(&g_lock);
    Writer *w = NULL;
    for (int i = 0; i < WRITERS && !w; i++) if (!g_writers[i].path) w = &g_writers[i];
    FILE *f = NULL;
    char *path = w ? strdup(host) : NULL;
    if (path && in_memory) f = rf_new();
    const bool direct = !f;
    if (direct) {
        pthread_mutex_unlock(&g_lock);
        if (in_memory) sf_changed(host);
        uint64_t begun = work_begin();
        f = fopen(host, mode);
        work_end(WORK_FILES, begun, 0);
        work_file(host);
        pthread_mutex_lock(&g_lock);
    }
    if (f && path) {
        know(name, SF_NOT_KNOWN, 0, 0, NULL);
        Known *k = find(name, true);
        if (k) k->writers++;
        w->f = f;
        w->path = path;
        w->in_memory = !direct;
        path = NULL;
    }
    pthread_mutex_unlock(&g_lock);
    free(path);
    return f;
}

bool sf_close(FILE *f, int *result) {
    pthread_mutex_lock(&g_lock);
    Writer *w = NULL;
    for (int i = 0; i < WRITERS && !w; i++) if (g_writers[i].path && g_writers[i].f == f) w = &g_writers[i];
    if (!w) { pthread_mutex_unlock(&g_lock); return false; }
    const Writer mine = *w;
    pthread_mutex_unlock(&g_lock);

    char *out = NULL;
    size_t size = 0;
    if (mine.in_memory) {
        out = rf_take(f, &size);
        *result = rf_close(f);
    } else {
        uint64_t begun = work_begin();
        *result = fclose(f);
        work_end(WORK_FILES, begun, 0);
    }
    pthread_mutex_lock(&g_lock);
    *w = (Writer){ 0 };
    const char *name = name_of(mine.path);
    Known *k = find(name, false);
    if (k && k->writers) k->writers--;
    know(name, SF_NOT_KNOWN, 0, 0, NULL);
    bool done = false;
    if (mine.in_memory && !out) {                // no memory for it: there is no such file then. (The old one would be sent to the server as the town of now)
        *result = EOF;
        know(name, SF_MISSING, 0, 0, NULL);
        done = hand_over(mine.path, NULL, 0);
    }
    if (out) {
        know(name, SF_THERE, (uint32_t)size, plat_realtime_us() / 1000000, out);
        done = hand_over(mine.path, out, size);
        if (!done) *result = put(&(Task){ NULL, mine.path, out, size }) ? 0 : EOF;
    }
    pthread_mutex_unlock(&g_lock);
    if (done) return true;                       // (both were given away)
    heap_give(out);
    free(mine.path);
    return true;
}

int sf_remove(const char *host) {
    const char *name = name_of(host);
    pthread_mutex_lock(&g_lock);
    const Known *k = find(name, false);
    const SfState s = k ? k->state : SF_NOT_KNOWN;
    char *path = s == SF_THERE ? strdup(host) : NULL;
    if (path) {
        know(name, SF_MISSING, 0, 0, NULL);
        if (hand_over(path, NULL, 0)) { pthread_mutex_unlock(&g_lock); return 0; }
        free(path);
    }
    pthread_mutex_unlock(&g_lock);
    if (s == SF_MISSING) { errno = ENOENT; return -1; }
    sf_changed(host);
    uint64_t begun = work_begin();
    const int r = unlink(host), e = errno;
    work_end(WORK_FILES, begun, 0);
    pthread_mutex_lock(&g_lock);
    know(name, r == 0 || e == ENOENT ? SF_MISSING : SF_NOT_KNOWN, 0, 0, NULL);
    pthread_mutex_unlock(&g_lock);
    errno = e;
    return r;
}
