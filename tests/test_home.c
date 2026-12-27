// Bench test of the page on the home screen (setup/livearea.c), with two pictures of our own in the place of the game's.
#include "../src/setup/livearea.h"
#include "../src/setup/zip.h"
#include "../src/core/log.h"
#include "../src/core/settings.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void n16(uint8_t *p, unsigned v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void n32(uint8_t *p, uint32_t v) { n16(p, v & 0xffff); n16(p + 2, v >> 16); }
static uint32_t big(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// A picture as the game has them: w x h filled in a room of pitch x rows. Red goes up to the right, green downwards
static uint8_t *splash(int pitch, int rows, int w, int h, int blue, size_t *size) {
    uint8_t *f = calloc(1, *size = 8 + (size_t)pitch * (size_t)rows * 4);
    n16(f + 4, (unsigned)pitch);
    n16(f + 6, (unsigned)rows);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        uint8_t *p = f + 8 + (y * pitch + x) * 4;
        p[0] = blue ? 10 : (uint8_t)(x * 255 / w);
        p[1] = blue ? 20 : (uint8_t)(y * 255 / h);
        p[2] = (uint8_t)blue;
        p[3] = 255;
    }
    return f;
}

static void package(const char *path, int parts, size_t cut) {
    static const char *const names[2] = { "splashscreen.rgb", "lang_en.rgb" };
    uint8_t list[600], *f[2];
    size_t size[2], at = 0, n = 0;
    f[0] = splash(2048, 1024, 1389, 568, 0, &size[0]);
    f[1] = splash(512, 512, 366, 286, 250, &size[1]);
    mkdirs_for(path);
    FILE *o = fopen(path, "wb");
    for (int i = 0; i < parts; i++) {
        const unsigned l = (unsigned)strlen(names[i]);
        uint8_t h[30] = "PK\3\4", *c = list + n;
        const uint32_t sum = (uint32_t)crc32(0, f[i], size[i]);
        n32(h + 14, sum); n32(h + 18, size[i]); n32(h + 22, size[i]); n16(h + 26, l);
        memset(c, 0, 46);
        memcpy(c, "PK\1\2", 4);
        n32(c + 16, sum); n32(c + 20, size[i]); n32(c + 24, size[i]); n16(c + 28, l); n32(c + 42, at);
        memcpy(c + 46, names[i], l);
        n += 46 + l;
        fwrite(h, 1, 30, o);
        fwrite(names[i], 1, l, o);
        fwrite(f[i], 1, size[i] - (i == parts - 1 ? cut : 0), o);
        at += 30 + l + size[i] - (i == parts - 1 ? cut : 0);
        free(f[i]);
    }
    for (int i = parts; i < 2; i++) free(f[i]);
    uint8_t end[22] = "PK\5\6";
    n16(end + 8, (unsigned)parts); n16(end + 10, (unsigned)parts); n32(end + 12, n); n32(end + 16, at);
    fwrite(list, 1, n, o);
    fwrite(end, 1, 22, o);
    fclose(o);
}

// The donut: 40 x 30, red, with two bytes a pixel, in a room of 44 x 32
static void package_donut(const char *path) {
    const char *name = "loading_donut.rgb";
    const unsigned l = (unsigned)strlen(name), size = 8 + 44 * 32 * 2;
    uint8_t *f = calloc(1, size), h[30] = "PK\3\4", c[46] = "PK\1\2", end[22] = "PK\5\6";
    n16(f + 4, 44); n16(f + 6, 32);
    for (int y = 0; y < 30; y++) for (int x = 0; x < 40; x++) n16(f + 8 + (y * 44 + x) * 2, 0xf00f);
    const uint32_t sum = (uint32_t)crc32(0, f, size);
    n32(h + 14, sum); n32(h + 18, size); n32(h + 22, size); n16(h + 26, l);
    n32(c + 16, sum); n32(c + 20, size); n32(c + 24, size); n16(c + 28, l);
    n16(end + 8, 1); n16(end + 10, 1); n32(end + 12, 46 + l); n32(end + 16, 30 + l + size);
    mkdirs_for(path);
    FILE *o = fopen(path, "wb");
    fwrite(h, 1, 30, o); fwrite(name, 1, l, o); fwrite(f, 1, size, o);
    fwrite(c, 1, 46, o); fwrite(name, 1, l, o); fwrite(end, 1, 22, o);
    fclose(o);
    free(f);
}

typedef struct { int w, h; bool clear; uint8_t colors[768], *rows; } Png;
static bool png_read(const char *path, Png *p) {
    static uint8_t f[1 << 20];
    FILE *i = fopen(path, "rb");
    memset(p, 0, sizeof *p);
    if (!i) return false;
    const size_t n = fread(f, 1, sizeof f, i);
    fclose(i);
    bool ended = false;
    if (n < 8 || memcmp(f, "\x89PNG\r\n\x1a\n", 8)) return false;
    for (size_t at = 8; at + 12 <= n && !ended;) {
        const uint32_t l = big(f + at);
        const uint8_t *d = f + at + 8;
        if (at + 12 + l > n || big(d + l) != (uint32_t)crc32(0, f + at + 4, l + 4)) return false;
        if (!memcmp(d - 4, "IHDR", 4)) { p->w = (int)big(d); p->h = (int)big(d + 4); if (d[8] != 8 || d[9] != 3) return false; }
        if (!memcmp(d - 4, "PLTE", 4)) { if (l != 768) return false; memcpy(p->colors, d, 768); }
        if (!memcmp(d - 4, "tRNS", 4)) p->clear = l == 1 && !d[0];
        if (!memcmp(d - 4, "IDAT", 4)) {
            uLongf size = (uLongf)((p->w + 1) * p->h);
            p->rows = malloc(size);
            if (uncompress(p->rows, &size, d, l) != Z_OK || size != (uLongf)((p->w + 1) * p->h)) return false;
        }
        ended = !memcmp(d - 4, "IEND", 4);
        at += 12 + l;
    }
    return ended && p->rows;
}
// The average of the 9x9 pixels around it
static void around(const Png *p, int x, int y, int out[3]) {
    int sum[3] = { 0 };
    for (int v = y - 4; v <= y + 4; v++) for (int u = x - 4; u <= x + 4; u++) for (int k = 0; k < 3; k++) sum[k] += p->colors[p->rows[v * (p->w + 1) + u + 1] * 3 + k];
    for (int k = 0; k < 3; k++) out[k] = sum[k] / 81;
}
static bool near(const int c[3], int r, int g, int b) { return abs(c[0] - r) < 6 && abs(c[1] - g) < 6 && abs(c[2] - b) < 6; }

static void prepare(void) { livearea_prepare(); while (livearea_frame()) plat_sleep_ms(1); }

int main(void) {
    char from[300], dir[300], path[330];
    struct stat st;
    log_init(NULL);
    snprintf(from, sizeof from, "%s/app/files/core/core-splashes-small/1", plat_data_dir());
    snprintf(dir, sizeof dir, "%s/app/livearea", plat_data_dir());
    snprintf(path, sizeof path, "%s/bg.png", dir);

    CHECK(!livearea_make(dir));                                              // no such file
    prepare();
    CHECK(!settings_number("home-picture", 0) && stat(path, &st) != 0);
    package(from, 1, 0);
    CHECK(!livearea_make(dir) && stat(path, &st) != 0);                       // a picture is missing: nothing is written
    package(from, 2, 5000);
    CHECK(!livearea_make(dir) && stat(path, &st) != 0);                       // one is cut short

    package(from, 2, 0);
    char large[300], bubble[300];
    snprintf(large, sizeof large, "%s/app/files/core/core-large/1", plat_data_dir());
    snprintf(bubble, sizeof bubble, "%s/bubble.png", plat_data_dir());
    CHECK(!livearea_bubble(bubble) && stat(bubble, &st) != 0);                // no donut
    package_donut(large);
    prepare();
    CHECK(settings_number("home-picture", 0) && settings_number("home-picture-made", 0));
    Png p;
    int c[3];
    CHECK(png_read(bubble, &p) && p.w == 128 && p.h == 128 && !p.clear);       // the bubble: the donut in the middle, the sky around it
    if (p.rows) {
        around(&p, 64, 64, c); CHECK(near(c, 255, 0, 0));
        around(&p, 20, 64, c); CHECK(near(c, 255, 0, 0));
        around(&p, 108, 64, c); CHECK(near(c, 255, 0, 0));
        around(&p, 64, 6, c); CHECK(c[2] > 200 && c[0] < 130);
        around(&p, 64, 120, c); CHECK(c[2] > 200 && c[0] > 150);
        free(p.rows);
    }
    CHECK(png_read(path, &p) && p.w == 840 && p.h == 500 && !p.clear);
    if (p.rows) {
        const float scale = 564.0f / 500;
        static const int spots[][2] = { { 200, 100 }, { 800, 30 }, { 300, 450 }, { 600, 240 }, { 20, 480 } };
        for (int i = 0; i < 5; i++) {
            around(&p, spots[i][0], spots[i][1], c);
            CHECK(near(c, (int)(((float)spots[i][0] * scale) * 255 / 1389), (int)((float)spots[i][1] * scale * 255 / 568), 0));
        }
        around(&p, 420, 200, c);
        CHECK(near(c, 10, 20, 250));                                         // the letters: in the box, above the start button, in the middle
        static const int others[][2] = { { 420, 135 }, { 420, 262 }, { 330, 200 }, { 510, 200 } };
        for (int i = 0; i < 4; i++) { around(&p, others[i][0], others[i][1], c); CHECK(!near(c, 10, 20, 250)); }
        int first = 0, last = 0;
        for (int x = 0; x < p.w; x++) if (p.colors[p.rows[200 * (p.w + 1) + x + 1] * 3 + 2] > 150) { if (!first) first = x; last = x; }
        CHECK(first > 340 && abs(first + last - 839) <= 2);
        free(p.rows);
    }
    CHECK(stat(path, &st) == 0 && st.st_size < 700 * 1024);
    snprintf(path, sizeof path, "%s/startup.png", dir);
    CHECK(png_read(path, &p) && p.w == 280 && p.h == 158 && p.clear);
    if (p.rows) { int seen = 0; for (int i = 0; i < 281 * 158; i++) seen += p.rows[i]; CHECK(!seen); free(p.rows); }

    remove(path);                                                            // a second time does nothing...
    prepare();
    CHECK(stat(path, &st) != 0);
    settings_set_number("home-picture", 77);                                 // ...until the app was installed anew: what is there is used again
    prepare();
    CHECK(settings_number("home-picture", 0) != 77 && stat(path, &st) != 0);
    settings_set_number("home-picture", 77);
    snprintf(path, sizeof path, "%s/template.xml", dir);
    remove(path);                                                            // and what isn't there is made
    prepare();
    CHECK(stat(path, &st) == 0);

    // A loading picture of one's own, picked by name: the page has it, and the game's again when it is not picked any more
    char own[360];
    snprintf(own, sizeof own, "%s/customization", plat_data_dir());
    mkdir(own, 0777);
    strcat(own, "/loading-pictures");
    mkdir(own, 0777);
    strcat(own, "/mine.png");
    CHECK(!rename(bubble, own));                                             // (any PNG: here the bubble, red in the middle)
    settings_set("loading-picture", "mine.png");
    prepare();
    snprintf(path, sizeof path, "%s/bg.png", dir);
    CHECK(png_read(path, &p) && p.w == 840 && p.h == 500);
    if (p.rows) { around(&p, 420, 250, c); CHECK(near(c, 255, 0, 0)); free(p.rows); }
    settings_set("loading-picture", "");
    prepare();
    CHECK(png_read(path, &p));
    if (p.rows) { around(&p, 420, 200, c); CHECK(near(c, 10, 20, 250)); free(p.rows); }

    printf("home screen tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
