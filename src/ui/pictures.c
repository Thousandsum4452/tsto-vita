// See pictures.h.
#include "pictures.h"
#include "player.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

// The reader of PNG and JPG files: stb_image (libs/stb, public domain)
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 4096
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../libs/stb/stb_image.h"
#pragma GCC diagnostic pop

enum { MOST_DOTS = 2048 * 1536 };                           // a bigger one takes more memory than there is to spare

static void folder(char *out, size_t size) { snprintf(out, size, "%s/customization/loading-pictures", plat_data_dir()); }
static bool is_picture(const char *name) {
    const char *dot = strrchr(name, '.');
    return name[0] != '.' && dot && (!strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg"));
}
static int by_name(const void *a, const void *b) { return strcasecmp(a, b); }

int pictures_list(PictureName *names) {
    char path[400];
    snprintf(path, sizeof path, "%s/customization", plat_data_dir());
    mkdir(path, 0777);
    folder(path, sizeof path);
    mkdir(path, 0777);
    DIR *d = opendir(path);
    if (!d) return 0;
    int n = 0;
    for (const struct dirent *e; n < PICTURES_MOST && (e = readdir(d)) != NULL;)
        if (is_picture(e->d_name) && strlen(e->d_name) < PICTURE_NAME) strcpy(names[n++], e->d_name);
    closedir(d);
    qsort(names, (size_t)n, sizeof *names, by_name);
    return n;
}

const char *pictures_chosen(void) { return settings_get("loading-picture", ""); }
void pictures_choose(const char *name) { settings_set("loading-picture", name); }

static bool path_of(const char *name, char *path, size_t size) {
    char at[400];
    folder(at, sizeof at);
    snprintf(path, size, "%s/%s", at, name);
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}
bool pictures_one(char *path, size_t size) {
    const char *name = pictures_chosen();
    return *name && strcmp(name, "random") && path_of(name, path, size);
}
bool pictures_for_this_run(char *path, size_t size) {
    static char run[500];
    static bool known;
    if (!known) {
        known = true;
        if (!strcmp(pictures_chosen(), "random")) {
            static PictureName names[PICTURES_MOST];
            const int n = pictures_list(names);
            if (n) {
                int k = (int)((plat_realtime_us() >> 4) % (uint64_t)n);
                if (n > 1 && !strcmp(names[k], settings_get("loading-picture-last", ""))) k = (k + 1) % n;      // not the same twice in a row
                settings_set("loading-picture-last", names[k]);
                path_of(names[k], run, sizeof run);
            }
        } else if (!pictures_one(run, sizeof run)) run[0] = 0;
    }
    snprintf(path, size, "%s", run);
    return run[0] != 0;
}

// The average of the dots of `from` between (x0, y0) and (x1, y1), in 256ths of a dot: what a smaller picture is made of, and, over one dot, a bigger one
static uint32_t average(const uint8_t *from, int pitch, int x0, int y0, int x1, int y1) {
    uint64_t sum[3] = { 0 }, all = 0;
    for (int y = y0 & ~255; y < y1; y += 256) {
        const uint64_t high = (uint64_t)((y + 256 < y1 ? y + 256 : y1) - (y > y0 ? y : y0));
        for (int x = x0 & ~255; x < x1; x += 256) {
            const uint64_t part = high * (uint64_t)((x + 256 < x1 ? x + 256 : x1) - (x > x0 ? x : x0));
            const uint8_t *p = from + (size_t)(y >> 8) * (size_t)pitch * 4 + (size_t)(x >> 8) * 4;
            for (int k = 0; k < 3; k++) sum[k] += part * p[k] * p[3] / 255;              // (what is seen through is black)
            all += part;
        }
    }
    if (!all) return 0xff000000u;
    return 0xff000000u | (uint32_t)(sum[2] / all) << 16 | (uint32_t)(sum[1] / all) << 8 | (uint32_t)(sum[0] / all);
}

bool pictures_fill(const char *path, uint32_t *to, int w, int h) {
    int pw = 0, ph = 0, in = 0;
    if (!stbi_info(path, &pw, &ph, &in) || pw < 2 || ph < 2 || (int64_t)pw * ph > MOST_DOTS) {
        LOGW("pictures", "%s: not a PNG or JPG that can be used (%d x %d; at most 2048 x 1536)", path, pw, ph);
        return false;
    }
    uint8_t *from = stbi_load(path, &pw, &ph, &in, 4);
    if (!from) { LOGW("pictures", "%s can't be read: %s", path, stbi_failure_reason()); return false; }
    // The middle part of it that has the shape of `to`, in 256ths of a dot
    int64_t wide = (int64_t)pw * 256, high = (int64_t)ph * 256;
    if (wide * h > high * w) wide = high * w / h; else high = wide * h / w;
    const int64_t left = ((int64_t)pw * 256 - wide) / 2, top = ((int64_t)ph * 256 - high) / 2;
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        int x0 = (int)(left + wide * x / w), x1 = (int)(left + wide * (x + 1) / w), y0 = (int)(top + high * y / h), y1 = (int)(top + high * (y + 1) / h);
        if (x1 - x0 < 256) { x0 = (x0 + x1) / 2 - 128; x0 = x0 < 0 ? 0 : x0 > (pw - 1) * 256 ? (pw - 1) * 256 : x0; x1 = x0 + 256; }  // bigger: between two dots
        if (y1 - y0 < 256) { y0 = (y0 + y1) / 2 - 128; y0 = y0 < 0 ? 0 : y0 > (ph - 1) * 256 ? (ph - 1) * 256 : y0; y1 = y0 + 256; }
        to[(size_t)y * (size_t)w + (size_t)x] = average(from, pw, x0, y0, x1, y1);
    }
    stbi_image_free(from);
    return true;
}

const uint32_t *pictures_preview(const char *name) {
    static uint32_t seen[UI_PREVIEW_W * UI_PREVIEW_H];
    static PictureName of;
    static bool good;
    if (strcmp(of, name)) {
        char path[500];
        snprintf(of, sizeof of, "%s", name);
        good = path_of(name, path, sizeof path) && pictures_fill(path, seen, UI_PREVIEW_W, UI_PREVIEW_H);
    }
    return good ? seen : NULL;
}
