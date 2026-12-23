// Where the game's content is found on the memory card (see content.h).
#include "content.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <dirent.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static bool is_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISREG(st.st_mode);
}

static bool ends_with_ci(const char *s, const char *tail) {
    size_t n = strlen(s), t = strlen(tail);
    return n >= t && !strcasecmp(s + n - t, tail);
}

// ---- the zip check -------------------------------------------------------------------------------------
// A zip ends with its end record (signature PK 5 6, 22 bytes, then a comment of the length it gives).
// A copy that stopped early, an empty file or a cloud placeholder has none.
bool content_is_zip_end(const unsigned char *b, size_t n) {
    if (n < 22) return false;
    for (size_t i = n - 22 + 1; i-- > 0;) {
        if (b[i] == 'P' && b[i + 1] == 'K' && b[i + 2] == 5 && b[i + 3] == 6) {
            size_t comment = (size_t)b[i + 20] | (size_t)b[i + 21] << 8;
            if (i + 22 + comment == n) return true;
        }
    }
    return false;
}

bool content_zip_ok(const char *path, uint64_t *size) {
    if (size) *size = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    bool ok = false;
    if (fseek(f, 0, SEEK_END) == 0) {
        long n = ftell(f);
        if (size && n > 0) *size = (uint64_t)n;
        size_t most = n < 0 ? 0 : (size_t)n < 22 + 65535 ? (size_t)n : 22 + 65535;
        size_t tail = most < 1024 ? most : 1024;          // no comment is the usual case: the last 1 KB
        unsigned char *b = most >= 22 ? malloc(most) : NULL;
        while (b) {
            if (fseek(f, n - (long)tail, SEEK_SET) != 0 || fread(b, 1, tail, f) != tail) break;
            if ((ok = content_is_zip_end(b, tail)) || tail == most) break;
            tail = most;
        }
        free(b);
    }
    fclose(f);
    return ok;
}

// FOUND, DAMAGED (a file, but not a whole zip) or MISSING
static ContentState check(const char *path) {
    if (!is_file(path)) return CONTENT_MISSING;
    if (!ends_with_ci(path, ".zip")) return CONTENT_FOUND;
    return content_zip_ok(path, NULL) ? CONTENT_FOUND : CONTENT_DAMAGED;
}

// ---- the list of files under the dlc folder ------------------------------------------------------------
typedef struct { char *name, *path, *parent; } Entry;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static Entry *g_files;
static int g_nfiles, g_capfiles;
static bool g_scanned;

static void add_file(const char *name, const char *path, const char *parent) {
    if (g_nfiles == g_capfiles) {
        int cap = g_capfiles ? g_capfiles * 2 : 1024;
        Entry *e = realloc(g_files, (size_t)cap * sizeof *e);
        if (!e) return;
        g_files = e;
        g_capfiles = cap;
    }
    g_files[g_nfiles++] = (Entry){ strdup(name), strdup(path), strdup(parent) };
}

// Zip files under dir, three folders deep at most. Folders are told from files by opening them
// (content files all end in .zip, so that is rarely needed).
static void scan(const char *dir, const char *dir_name, int depth) {
    DIR *d = opendir(dir);
    if (!d) return;
    struct dirent *e;
    char path[768];
    while ((e = readdir(d))) {
        const char *name = e->d_name;
        if (!strcmp(name, ".") || !strcmp(name, "..") || ends_with_ci(name, ".part")) continue;
        snprintf(path, sizeof path, "%s/%s", dir, name);
        if (ends_with_ci(name, ".zip")) add_file(name, path, dir_name);
        else if (depth < 3 && !strchr(name, '.')) scan(path, name, depth + 1);   // folders have no "."
    }
    closedir(d);
}

// Listing the dlc folder takes long on the Vita (2781 files: 25 s in the logs of 22 Dec 2026), so it is only
// done when a file is not where it belongs. Called with g_lock held.
static void ensure_scanned(void) {
    if (g_scanned) return;
    uint64_t t = plat_ms();
    char dlc[512];
    snprintf(dlc, sizeof dlc, "%s/dlc", plat_data_dir());
    scan(dlc, "dlc", 0);
    g_scanned = true;
    LOGI("content", "%d content files on the memory card (under %s, %llu ms to list)", g_nfiles, dlc,
         (unsigned long long)(plat_ms() - t));
}

void content_rescan(void) {
    pthread_mutex_lock(&g_lock);
    for (int i = 0; i < g_nfiles; i++) { free(g_files[i].name); free(g_files[i].path); free(g_files[i].parent); }
    g_nfiles = 0;
    g_scanned = false;
    pthread_mutex_unlock(&g_lock);
}

// The best file named like rel's last part: a sound one before a damaged one, in rel's own folder first.
static ContentState find_by_name(const char *rel, char *out, size_t n) {
    const char *name = strrchr(rel, '/');
    name = name ? name + 1 : rel;
    char folder[256] = "";
    const char *slash = strrchr(rel, '/');
    if (slash) {
        const char *start = slash;
        while (start > rel && start[-1] != '/') start--;
        snprintf(folder, sizeof folder, "%.*s", (int)(slash - start), start);
    }
    if (!*name) return CONTENT_MISSING;
    pthread_mutex_lock(&g_lock);
    ensure_scanned();
    ContentState best = CONTENT_MISSING;
    int best_score = -1;
    for (int i = 0; i < g_nfiles; i++) {
        if (strcasecmp(g_files[i].name, name)) continue;
        ContentState st = check(g_files[i].path);
        if (st == CONTENT_MISSING) continue;
        int score = (st == CONTENT_FOUND ? 2 : 0) + (folder[0] && !strcasecmp(g_files[i].parent, folder) ? 1 : 0);
        if (score > best_score) {
            best_score = score;
            best = st;
            snprintf(out, n, "%s", g_files[i].path);
        }
    }
    pthread_mutex_unlock(&g_lock);
    return best;
}

// ---- looking content up --------------------------------------------------------------------------------
// No way out of the data folder ("..") and no absolute paths
static bool safe(const char *rel) { return rel[0] && rel[0] != '/' && !strstr(rel, "..") && !strchr(rel, ':'); }

// rel in the data folder, then in its dlc folder
static ContentState try_rel(const char *rel, char *out, size_t n) {
    if (!safe(rel)) return CONTENT_MISSING;
    snprintf(out, n, "%s/%s", plat_data_dir(), rel);
    ContentState st = check(out);
    if (st == CONTENT_FOUND) return st;
    char other[512];
    snprintf(other, sizeof other, "%s/dlc/%s", plat_data_dir(), rel);
    ContentState st2 = check(other);
    if (st2 != CONTENT_MISSING && (st == CONTENT_MISSING || st2 == CONTENT_FOUND)) {
        snprintf(out, n, "%s", other);
        return st2;
    }
    return st;
}

ContentState content_find(const char *url, char *out, size_t n, char *rel, size_t nrel) {
    char path[512];
    const char *p = url;
    const char *scheme = strstr(p, "://");
    if (scheme) {                                // drop "http://host"
        p = strchr(scheme + 3, '/');
        if (!p) p = "/";
    }
    snprintf(path, sizeof path, "%s", p);
    char *q = strpbrk(path, "?#");
    if (q) *q = 0;

    // The part that names the file: after ".../simpsons/", else after "/gameasset/", else all of it
    const char *r = strstr(path, "/simpsons/");
    if (r) r += strlen("/simpsons/");
    else if ((r = strstr(path, "/gameasset/"))) r += strlen("/gameasset/");
    else r = path[0] == '/' ? path + 1 : path;
    if (rel && nrel) snprintf(rel, nrel, "%s", r);
    if (!safe(r)) return CONTENT_MISSING;

    // 1. where it belongs
    char damaged[512] = "";
    ContentState st = try_rel(r, out, n);
    if (st == CONTENT_FOUND) return st;
    if (st == CONTENT_DAMAGED) snprintf(damaged, sizeof damaged, "%s", out);

    // 2. a package folder copied without the folders above it: its last two parts (folder/file)
    const char *last = strrchr(r, '/');
    if (last && last > r) {
        const char *two = last - 1;
        while (two > r && two[-1] != '/') two--;
        if (two != r) {
            st = try_rel(two, out, n);
            if (st == CONTENT_FOUND) return st;
            if (st == CONTENT_DAMAGED && !damaged[0]) snprintf(damaged, sizeof damaged, "%s", out);
        }
    }

    // 3. by its file name anywhere under the dlc folder (not the indexes: they have to be in dlc
    //    itself, and the game asks for one that never existed, DLCIndex-v4-69-5-...)
    if (!strncmp(r, "dlc/", 4)) {
        if (damaged[0]) { snprintf(out, n, "%s", damaged); return CONTENT_DAMAGED; }
        return CONTENT_MISSING;
    }
    st = find_by_name(r, out, n);
    if (st == CONTENT_FOUND) {
        LOGI("content", "%s: found as %s", r, out);
        return st;
    }
    if (damaged[0]) { snprintf(out, n, "%s", damaged); return CONTENT_DAMAGED; }
    return st;
}

// ---- another size of a missing package -----------------------------------------------------------------
// Packages come in sizes, a word before the revision: NAME-SIZE-rREV-CODE.zip or NAME-SIZE-LANG-rREV-CODE.zip.
// The game on the Vita picks the "iphone" menus and the "25" pictures; content downloaded with the PC's sizes
// (ipad3, 100) has the same packages in the wrong size, which the game cannot use (each size is signed).
static const char *const g_sizes[][4] = {
    {"25", "50", "100", NULL},
    {"iphone", "retina", "ipad", "ipad3"},
    {"wav", "mp3", "caf", NULL},
};

bool content_other_size(const char *rel, char *size, size_t nsize, char *have, size_t nhave) {
    const char *base = strrchr(rel, '/');
    base = base ? base + 1 : rel;
    const char *r = NULL;                        // the last "-r<digit>"
    for (const char *p = base; (p = strstr(p, "-r")); p++)
        if (p[2] >= '0' && p[2] <= '9') r = p;
    if (!r) return false;
    for (const char *end = r; end > base;) {     // the last two words before it
        const char *dash = end - 1;
        while (dash > base && *dash != '-') dash--;
        if (*dash != '-') return false;
        size_t len = (size_t)(end - dash - 1);
        for (size_t g = 0; g < sizeof g_sizes / sizeof g_sizes[0]; g++) {
            int mine = -1;
            for (int k = 0; k < 4 && g_sizes[g][k]; k++)
                if (strlen(g_sizes[g][k]) == len && !strncasecmp(dash + 1, g_sizes[g][k], len)) mine = k;
            if (mine < 0) continue;
            for (int k = 0; k < 4 && g_sizes[g][k]; k++) {
                if (k == mine) continue;
                char other[256], found[512];
                snprintf(other, sizeof other, "%.*s%s%s", (int)(dash + 1 - rel), rel, g_sizes[g][k], dash + 1 + len);
                if (find_by_name(other, found, sizeof found) == CONTENT_FOUND) {
                    snprintf(size, nsize, "%s", g_sizes[g][mine]);
                    snprintf(have, nhave, "%s", g_sizes[g][k]);
                    return true;
                }
            }
            return false;
        }
        end = dash;
    }
    return false;
}

// ---- the list of what was missing ----------------------------------------------------------------------
void content_note_missing(const char *rel) {
    if (!rel || !safe(rel)) return;
    char path[512], line[512];
    snprintf(path, sizeof path, "%s/missing-content.txt", plat_data_dir());
    pthread_mutex_lock(&g_lock);
    bool there = false;
    FILE *f = fopen(path, "r");
    if (f) {
        while (!there && fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            there = !strcmp(line, rel);
        }
        fclose(f);
    }
    if (!there && (f = fopen(path, "a"))) {
        fprintf(f, "%s\n", rel);
        fclose(f);
    }
    pthread_mutex_unlock(&g_lock);
}
