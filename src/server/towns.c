// The towns on this memory card, one folder each: <data>/towns/NAME/ with
//   town.pb, town-previous.pb   the town as the game last saved it, and the save before (town.c)
//   donuts.txt                  its donuts
// (0.2.6 and 0.2.7 had a player for each town as well, account.txt. Now there is one for all, since the game logs in
// before the town is chosen: login.c, and forget_copy() in town.c.)
// Up to 0.2.5 there was one town, in <data>/server/: it becomes "Town 1".
#include "towns.h"
#include "pb.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static const char *const g_files[] = { "town.pb", "town-previous.pb", "donuts.txt", "account.txt", "town-new.pb" };
enum { FILES = 5, ACCOUNT = 3 };
static char g_chosen[48];

static void path_of(char *out, size_t n, const char *town, const char *file) {
    snprintf(out, n, "%s/towns/%s%s%s", plat_data_dir(), town, file[0] ? "/" : "", file);
}

static bool exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

static void *whole_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *d = size > 0 ? malloc((size_t)size) : NULL;
    if (d && fread(d, 1, (size_t)size, f) != (size_t)size) { free(d); d = NULL; }
    fclose(f);
    if (d) *n = (size_t)size;
    return d;
}

// The folder for the towns; the one town of 0.2.5 and before moves into it
static void prepare(void) {
    static bool done;
    if (done) return;
    done = true;
    char dir[300], old[300], first[300];
    snprintf(dir, sizeof dir, "%s/towns", plat_data_dir());
    snprintf(old, sizeof old, "%s/server", plat_data_dir());
    path_of(first, sizeof first, "Town 1", "");
    mkdir(dir, 0777);
    if (exists(old) && !exists(first)) {
        if (rename(old, first) == 0) LOGI("town", "your town is now in towns/Town 1 (it was in server/)");
        else LOGW("town", "server/ could not be moved to towns/Town 1");
    }
}

// What the menu shows of a town: Data.LandMessage {userData = 3 {level = 3, money = 5}}
static void look_into(Town *t) {
    char path[400];
    struct stat st;
    path_of(path, sizeof path, t->name, "town.pb");
    if (stat(path, &st) != 0) {
        path_of(path, sizeof path, t->name, "town-previous.pb");
        if (stat(path, &st) != 0) return;
    }
    t->started = true;
    t->saved_at = (int64_t)st.st_mtime;
    size_t n = 0;
    void *d = whole_file(path, &n);
    PbIn in;
    PbField f;
    if (d) for (pb_in(&in, d, n); pb_next(&in, &f);) {
        PbIn part;
        PbField g;
        if (f.wire != 2 || f.field != 3) continue;
        for (pb_in(&part, f.data, f.len); pb_next(&part, &g);) {
            if (g.wire) continue;
            if (g.field == 3) t->level = (unsigned)g.v;
            if (g.field == 5) t->money = (unsigned)g.v;
        }
    }
    free(d);
    path_of(path, sizeof path, t->name, "donuts.txt");
    FILE *don = fopen(path, "r");
    char line[128];
    while (don && fgets(line, sizeof line, don)) sscanf(line, "balance=%lld", &t->donuts);
    if (don) fclose(don);
}

static int newest_first(const void *a, const void *b) {
    const Town *x = a, *y = b;
    if (x->saved_at != y->saved_at) return x->saved_at < y->saved_at ? 1 : -1;
    return strcmp(x->name, y->name);
}

int towns_list(Town *out, int max) {
    prepare();
    char dir[300];
    snprintf(dir, sizeof dir, "%s/towns", plat_data_dir());
    DIR *d = opendir(dir);
    int n = 0;
    struct dirent *e;
    while (d && n < max && (e = readdir(d))) {
        if (e->d_name[0] == '.' || strlen(e->d_name) >= sizeof out->name) continue;
        char path[400];
        struct stat st;
        path_of(path, sizeof path, e->d_name, "");
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) continue;
        memset(&out[n], 0, sizeof out[n]);
        snprintf(out[n].name, sizeof out[n].name, "%s", e->d_name);
        look_into(&out[n++]);
    }
    if (d) closedir(d);
    qsort(out, (size_t)n, sizeof *out, newest_first);
    return n;
}

static volatile bool g_asking, g_wanted, g_served;

void towns_choose(const char *name) {
    snprintf(g_chosen, sizeof g_chosen, "%s", name);
    settings_set("town", name);
    __atomic_store_n(&g_asking, false, __ATOMIC_RELEASE);
}

void towns_ask(void) { g_asking = true; }
bool towns_decided(void) { return !__atomic_load_n(&g_asking, __ATOMIC_ACQUIRE); }
bool towns_wanted(void) { return g_wanted; }
void towns_wait(void) {
    while (!towns_decided()) { g_wanted = true; plat_sleep_ms(20); }
    g_wanted = false;
    g_served = true;
}
bool towns_served(void) { return g_served; }

const char *towns_chosen(void) {
    if (g_chosen[0]) return g_chosen;
    prepare();
    char path[400], name[48];
    const char *last = settings_get("town", "");
    path_of(path, sizeof path, last, "");
    if (last[0] && exists(path)) { snprintf(g_chosen, sizeof g_chosen, "%s", last); return g_chosen; }
    Town one[1];
    if (towns_list(one, 1) == 1) towns_choose(one[0].name);
    else if (towns_new(name, sizeof name)) towns_choose(name);
    else snprintf(g_chosen, sizeof g_chosen, "Town 1");
    return g_chosen;
}

void towns_file(char *out, size_t n, const char *file) { path_of(out, n, towns_chosen(), file); }

void *towns_read(const char *file, size_t *n) {
    char path[400];
    towns_file(path, sizeof path, file);
    return whole_file(path, n);
}

bool towns_new(char *name, size_t n) {
    prepare();
    char path[400];
    for (int i = 1; i < 1000; i++) {
        snprintf(name, n, "Town %d", i);
        path_of(path, sizeof path, name, "");
        if (!exists(path)) return mkdir(path, 0777) == 0;
    }
    return false;
}

static bool copy(const char *from, const char *word, char *name, size_t n) {
    char a[400], b[400];
    for (int i = 1; ; i++) {
        if (i == 1) snprintf(name, n, "%.36s %s", from, word); else snprintf(name, n, "%.36s %s %d", from, word, i);
        path_of(b, sizeof b, name, "");
        if (!exists(b)) break;
        if (i == 1000) return false;
    }
    bool ok = mkdir(b, 0777) == 0;
    for (int i = 0; ok && i < ACCOUNT; i++) {
        size_t size = 0;
        path_of(a, sizeof a, from, g_files[i]);
        path_of(b, sizeof b, name, g_files[i]);
        void *d = whole_file(a, &size);
        if (!d) continue;
        FILE *f = fopen(b, "wb");
        ok = f && fwrite(d, 1, size, f) == size;
        if (f && fclose(f) != 0) ok = false;
        free(d);
    }
    if (!ok) { LOGW("town", "%s could not be copied (memory card full?)", from); towns_delete(name); }
    return ok;
}

bool towns_copy(const char *from, char *name, size_t n) { return copy(from, "copy", name, n); }
bool towns_copy_as(const char *from, const char *word, char *name, size_t n) { return copy(from, word, name, n); }

bool towns_is_test(void) {
    const char *t = strstr(towns_chosen(), " test");
    return t && (!t[5] || t[5] == ' ');
}
bool towns_make_test(void) {
    char name[48];
    if (!copy(towns_chosen(), "test", name, sizeof name)) return false;
    LOGI("town", "%s is played from here on, a copy of %s for tests", name, towns_chosen());
    towns_choose(name);
    settings_set("town-in-game", name);          // (the game's own copy goes along: town.c)
    return true;
}

bool towns_delete(const char *name) {
    char path[400];
    for (int i = 0; i < FILES; i++) { path_of(path, sizeof path, name, g_files[i]); remove(path); strncat(path, ".new", sizeof path - strlen(path) - 1); remove(path); }
    path_of(path, sizeof path, name, "");
    if (!strcmp(name, g_chosen)) g_chosen[0] = 0;
    if (!strcmp(name, settings_get("town-in-game", ""))) settings_set("town-in-game", "");      // (a new one may get the same name)
    return rmdir(path) == 0;                     // (not when the user keeps something else in there)
}
