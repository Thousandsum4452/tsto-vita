#include "setup.h"
#include "manifest.h"
#include "zip.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define SETUP_VERSION 1

static const char *const LIBS[] = { "libc++_shared.so", "libNimble.so", "libscorpio-neon.so" };

const char *setup_lib_dir(void) {
    static char dir[256];
    snprintf(dir, sizeof dir, "%s/lib", plat_data_dir());
    return dir;
}

static bool find_apk(char *out, size_t n) {
    snprintf(out, n, "%s/game.apk", plat_data_dir());
    struct stat st;
    if (stat(out, &st) == 0) return true;
    DIR *d = opendir(plat_data_dir());
    if (!d) return false;
    struct dirent *e;
    bool found = false;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l > 4 && !strcasecmp(e->d_name + l - 4, ".apk")) {
            snprintf(out, n, "%s/%s", plat_data_dir(), e->d_name);
            found = true;
            break;
        }
    }
    closedir(d);
    return found;
}

// The marker says which APK (by size) the files came from.
static bool marker_matches(long apk_size) {
    char path[256], line[128];
    snprintf(path, sizeof path, "%s/setup.txt", plat_data_dir());
    FILE *f = fopen(path, "r");
    if (!f) return false;
    long size = -1;
    int version = 0;
    while (fgets(line, sizeof line, f)) {
        sscanf(line, "apk_size=%ld", &size);
        sscanf(line, "version=%d", &version);
    }
    fclose(f);
    return size == apk_size && version == SETUP_VERSION;
}

static void marker_write(long apk_size) {
    char path[256];
    snprintf(path, sizeof path, "%s/setup.txt", plat_data_dir());
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "version=%d\napk_size=%ld\n", SETUP_VERSION, apk_size);
    fclose(f);
}

typedef struct { SetupProgress cb; void *u; const char *what; uint64_t base, total; } Prog;
static void on_bytes(uint64_t done, uint64_t total, void *u) {
    (void)total;
    Prog *p = u;
    static uint64_t last;
    uint64_t now = p->base + done;
    if (p->cb && (now - last > (1 << 20) || now < last)) { last = now; p->cb(p->what, p->total ? (float)now / (float)p->total : 0, p->u); }
}

// Replaces or adds "key=value" lines.
static char *set_key(char *text, const char *key, const char *value) {
    size_t kl = strlen(key), cap = strlen(text) + strlen(value) + kl + 4;
    char *out = malloc(cap), *o = out;
    bool done = false;
    for (char *line = text; *line;) {
        char *end = strchr(line, '\n');
        size_t len = end ? (size_t)(end - line) : strlen(line);
        if (!strncmp(line, key, kl) && line[kl] == '=') {
            o += sprintf(o, "%s=%s\n", key, value);
            done = true;
        } else {
            memcpy(o, line, len);
            o += len;
            *o++ = '\n';
        }
        line += len + (end ? 1 : 0);
    }
    if (!done) o += sprintf(o, "%s=%s\n", key, value);
    *o = 0;
    free(text);
    return out;
}

SetupResult setup_run(SetupProgress cb, void *u, char *msg, size_t msgn) {
    char apk[512];
    if (!find_apk(apk, sizeof apk)) {
        snprintf(msg, msgn, "No APK found. Copy your Tapped Out APK (4.69.5, armeabi-v7a) to %s/game.apk", plat_data_dir());
        return SETUP_NO_APK;
    }
    struct stat st;
    stat(apk, &st);
    char lib0[512];
    snprintf(lib0, sizeof lib0, "%s/libscorpio-neon.so", setup_lib_dir());
    struct stat lst;
    if (marker_matches((long)st.st_size) && stat(lib0, &lst) == 0) return SETUP_OK;

    LOGI("setup", "setting up from %s (%ld bytes)", apk, (long)st.st_size);
    Zip z;
    if (!zip_open(&z, apk)) { snprintf(msg, msgn, "%s is not a readable APK.", apk); return SETUP_BAD_APK; }
    // the three libraries
    uint64_t total = 0;
    for (int i = 0; i < 3; i++) {
        char name[128];
        snprintf(name, sizeof name, "lib/armeabi-v7a/%s", LIBS[i]);
        const ZipEntry *e = zip_find(&z, name);
        if (!e) {
            snprintf(msg, msgn, "The APK has no %s. It must be the version with 32-bit ARM (armeabi-v7a) libraries.", name);
            zip_close(&z);
            return SETUP_BAD_APK;
        }
        total += e->size;
    }
    for (int i = 0; i < z.count; i++)
        if (!strncmp(z.entries[i].name, "assets/core/", 12) || !strncmp(z.entries[i].name, "assets/audio/", 13)) total += z.entries[i].size;
    Prog p = { cb, u, "Copying the game files from your APK", 0, total };
    bool ok = true;
    for (int i = 0; i < 3 && ok; i++) {
        char name[128], dest[512];
        snprintf(name, sizeof name, "lib/armeabi-v7a/%s", LIBS[i]);
        snprintf(dest, sizeof dest, "%s/%s", setup_lib_dir(), LIBS[i]);
        const ZipEntry *e = zip_find(&z, name);
        ok = zip_extract(&z, e, dest, on_bytes, &p);
        p.base += e->size;
    }
    int files = 0;
    for (int i = 0; i < z.count && ok; i++) {
        const ZipEntry *e = &z.entries[i];
        bool core = !strncmp(e->name, "assets/core/", 12), audio = !strncmp(e->name, "assets/audio/", 13);
        if ((!core && !audio) || e->name[strlen(e->name) - 1] == '/') continue;
        char dest[512];
        snprintf(dest, sizeof dest, "%s/app/files/%s", plat_data_dir(), e->name + 7);   // without "assets/"
        ok = zip_extract(&z, e, dest, on_bytes, &p);
        p.base += e->size;
        files++;
    }
    // the settings text
    char *meta = NULL;
    if (ok) {
        const ZipEntry *m = zip_find(&z, "AndroidManifest.xml"), *r = zip_find(&z, "resources.arsc");
        size_t mn = 0, rn = 0;
        void *mx = m ? zip_read(&z, m, &mn) : NULL, *rx = r ? zip_read(&z, r, &rn) : NULL;
        meta = mx ? manifest_init_meta(mx, mn, rx, rn) : NULL;
        free(mx);
        free(rx);
        if (!meta) ok = false;
    }
    zip_close(&z);
    if (!ok) {
        free(meta);
        snprintf(msg, msgn, "Copying from the APK failed (is the memory card full?). See the log.");
        return SETUP_FAILED;
    }
    meta = set_key(meta, "MayhemServerURL", SETUP_MAYHEM_URL);
    meta = set_key(meta, "DLCLocation", SETUP_DLC_URL);
    char path[256];
    snprintf(path, sizeof path, "%s/init-meta.txt", plat_data_dir());
    FILE *f = fopen(path, "w");
    if (!f || fputs(meta, f) < 0) ok = false;
    if (f) fclose(f);
    free(meta);
    if (!ok) { snprintf(msg, msgn, "Could not write %s.", path); return SETUP_FAILED; }
    marker_write((long)st.st_size);
    LOGI("setup", "done: 3 libraries, %d asset files", files);
    if (cb) cb("Done", 1.0f, u);
    return SETUP_OK;
}

char *setup_load_init_meta(void) {
    char path[256];
    snprintf(path, sizeof path, "%s/init-meta.txt", plat_data_dir());
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = calloc(1, (size_t)n + 1);
    if (fread(s, 1, (size_t)n, f) != (size_t)n) { free(s); s = NULL; }
    fclose(f);
    return s;
}
