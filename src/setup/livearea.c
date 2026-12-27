// See livearea.h. The title picture is in the package "core-splashes-small" (from the user's APK, setup.c), in parts; two of them are used: Springfield and
// the title's letters, each RGBA8888 behind 8 bytes with its size at 4 and 6, with empty room at its right and below. Nothing of it comes with the app.
//
// The page takes PNG files with a palette only, so the picture is brought down to 256 colours here: the box with the most different colours is cut in two
// until there are 256 (median cut), and what a pixel's colour is off is handed to its neighbours (Floyd-Steinberg), or the sky would show bands.
//
// The same is done for the app's bubble, with the donut the game shows while it loads (package "core-large"; two bytes a pixel there). An app without rights
// over the system can't change its bubble, so that picture is only laid ready in the data folder.
#include "livearea.h"
#include "zip.h"
#include "../ui/pictures.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

#define MADE 3                                   // counts up when the page is to look different: it is made again then
enum { W = 840, H = 500, GATE_W = 280, GATE_H = 158, BUBBLE = 128, DONUT = 104, COLORS = 256 };
// The room for the letters: in the box in the middle of the page, above its start button. Measured on a Vita: the inner side of the box is at x 285 to 555 and
// y 143 to 295, the button at x 356 to 485 and y 256 to 286. (Three pictures of the system hang over the upper edge of the page, x 275 to 569, down to y 65.)
enum { ROOM_X = 290, ROOM_Y = 147, ROOM_W = 260, ROOM_H = 105 };

static char g_own[500];                           // the user's loading picture, when one is picked by name
static const char *g_name = "";

typedef struct { uint8_t *file, *pixels; int pitch, left, top, w, h; } Splash;          // where its first pixel to be seen is and where the last (w, h): without the empty room

static bool splash_read(Splash *s, Zip *z, const char *name) {
    size_t size = 0;
    const ZipEntry *e = zip_find(z, name);
    memset(s, 0, sizeof *s);
    if (!e || !(s->file = zip_read(z, e, &size)) || size < 8) return false;
    s->pitch = s->file[4] | s->file[5] << 8;
    const int rows = s->file[6] | s->file[7] << 8;
    const size_t all = (size_t)s->pitch * (size_t)rows;
    if (!all || (size != 8 + all * 2 && size < 8 + all * 4)) return false;
    if (size == 8 + all * 2) {                                               // four bits for each of red, green, blue and alpha
        uint8_t *wide = malloc(8 + all * 4);
        if (!wide) return false;
        for (size_t i = 0; i < all; i++) {
            const uint8_t *p = s->file + 8 + i * 2;
            const uint8_t four[4] = { p[1] >> 4, p[1] & 15, p[0] >> 4, p[0] & 15 };
            for (int k = 0; k < 4; k++) wide[8 + i * 4 + (size_t)k] = (uint8_t)(four[k] * 17);
        }
        free(s->file);
        s->file = wide;
    }
    s->pixels = s->file + 8;
    for (int y = 0; y < rows; y++) for (int x = 0; x < s->pitch; x++) if (s->pixels[(y * s->pitch + x) * 4 + 3]) {
        if (!s->h) { s->top = y; s->left = x; }
        if (x < s->left) s->left = x;
        if (x >= s->w) s->w = x + 1;
        s->h = y + 1;
    }
    return s->w && s->h;
}

// The part of s from (from_x, from_y) on, `scale` of its pixels to one of ours, over the picture (wide x high) at (x, y): the average of all that falls into a pixel
static void put(uint8_t *to, int wide, int high, const Splash *s, float from_x, float from_y, float scale, int x, int y, int w, int h) {
    for (int j = 0; j < h && y + j < high; j++) for (int i = 0; i < w && x + i < wide; i++) {
        const float x0 = from_x + (float)i * scale, x1 = x0 + scale, y0 = from_y + (float)j * scale, y1 = y0 + scale;
        float sum[4] = { 0 }, all = 0;
        for (int v = (int)y0; v < y1 && v < s->h; v++) for (int u = (int)x0; u < x1 && u < s->w; u++) {
            const uint8_t *p = s->pixels + (v * s->pitch + u) * 4;
            const float share = ((u + 1 < x1 ? u + 1 : x1) - (u > x0 ? u : x0)) * ((v + 1 < y1 ? v + 1 : y1) - (v > y0 ? v : y0)), a = share * p[3] / 255;
            for (int k = 0; k < 3; k++) sum[k] += a * p[k];
            sum[3] += a;
            all += share;
        }
        if (all <= 0) continue;
        uint8_t *q = to + ((y + j) * wide + x + i) * 3;
        for (int k = 0; k < 3; k++) q[k] = (uint8_t)((sum[k] + (float)q[k] * (all - sum[3])) / all + 0.5f);
    }
}

// ---- 256 colours ------------------------------------------------------------------------------------------------------------
typedef struct { uint32_t n, sum[3]; } Shade;    // of the colours whose upper five bits are the same: how many, and their sum
typedef struct { int low[3], high[3]; uint32_t n; } Box;
#define SHADE(r, g, b) ((r) << 10 | (g) << 5 | (b))
#define EACH_SHADE(b) for (int r = (b)->low[0]; r <= (b)->high[0]; r++) for (int g = (b)->low[1]; g <= (b)->high[1]; g++) for (int l = (b)->low[2]; l <= (b)->high[2]; l++)

static void tighten(Box *b, const Shade *shades) {
    Box t = { { 31, 31, 31 }, { 0, 0, 0 }, 0 };
    EACH_SHADE(b) {
        const int c[3] = { r, g, l };
        const uint32_t n = shades[SHADE(r, g, l)].n;
        if (!n) continue;
        for (int k = 0; k < 3; k++) { if (c[k] < t.low[k]) t.low[k] = c[k]; if (c[k] > t.high[k]) t.high[k] = c[k]; }
        t.n += n;
    }
    *b = t;
}

static int find_colors(uint8_t colors[COLORS][3], const Shade *shades) {
    static Box box[COLORS];
    int n = 1;
    box[0] = (Box){ { 0, 0, 0 }, { 31, 31, 31 }, 0 };
    tighten(&box[0], shades);
    while (n < COLORS) {
        int cut = -1, along = 0;
        float most = 0;
        for (int i = 0; i < n; i++) for (int k = 0; k < 3; k++) {
            const int wide = box[i].high[k] - box[i].low[k];
            const float worth = (float)(wide * wide) * (float)box[i].n;
            if (worth > most) { most = worth; cut = i; along = k; }
        }
        if (cut < 0) break;                                                  // fewer colours than that
        uint32_t row[32] = { 0 }, before = 0;
        EACH_SHADE(&box[cut]) row[along == 0 ? r : along == 1 ? g : l] += shades[SHADE(r, g, l)].n;
        int at = box[cut].low[along];
        while (at < box[cut].high[along] - 1 && (before + row[at]) * 2 < box[cut].n) before += row[at++];
        box[n] = box[cut];
        box[cut].high[along] = at;
        box[n].low[along] = at + 1;
        tighten(&box[cut], shades);
        tighten(&box[n++], shades);
    }
    for (int i = 0; i < n; i++) {
        uint64_t sum[3] = { 0 };
        EACH_SHADE(&box[i]) for (int k = 0; k < 3; k++) sum[k] += shades[SHADE(r, g, l)].sum[k];
        for (int k = 0; k < 3; k++) colors[i][k] = box[i].n ? (uint8_t)(sum[k] / box[i].n) : 0;
    }
    return n;
}

// rgb becomes numbers of colours, one byte each, at the start of the same memory
static bool to_palette(uint8_t *rgb, int w, int h, uint8_t colors[COLORS][3]) {
    Shade *shades = calloc(32768, sizeof *shades);
    int16_t *nearest = malloc(32768 * sizeof *nearest);                      // looked for when a colour first comes by
    int (*off)[W + 2][3] = calloc(2, sizeof *off);                           // this row's and the next one's, in sixteenths
    const bool ok = shades && nearest && off;
    if (ok) {
        for (int i = 0; i < w * h; i++) {
            const uint8_t *p = rgb + i * 3;
            Shade *s = &shades[SHADE(p[0] >> 3, p[1] >> 3, p[2] >> 3)];
            s->n++;
            for (int k = 0; k < 3; k++) s->sum[k] += p[k];
        }
        const int n = find_colors(colors, shades);
        for (int i = 0; i < 32768; i++) nearest[i] = -1;
        for (int y = 0; y < h; y++) {
            int (*now)[3] = off[y & 1], (*next)[3] = off[~y & 1];
            memset(next, 0, sizeof *off);
            for (int x = 0; x < w; x++) {
                int c[3];
                for (int k = 0; k < 3; k++) { c[k] = rgb[(y * w + x) * 3 + k] + now[x + 1][k] / 16; c[k] = c[k] < 0 ? 0 : c[k] > 255 ? 255 : c[k]; }
                const int which = SHADE(c[0] >> 3, c[1] >> 3, c[2] >> 3);
                if (nearest[which] < 0) {
                    int best = 1 << 30;
                    for (int i = 0; i < n; i++) {
                        const int r = (c[0] | 7) - 3 - colors[i][0], g = (c[1] | 7) - 3 - colors[i][1], b = (c[2] | 7) - 3 - colors[i][2], d = 3 * r * r + 6 * g * g + b * b;
                        if (d < best) { best = d; nearest[which] = (int16_t)i; }
                    }
                }
                const uint8_t *is = colors[nearest[which]];
                for (int k = 0; k < 3; k++) {
                    const int e = c[k] - is[k];
                    now[x + 2][k] += e * 7;
                    next[x][k] += e * 3;
                    next[x + 1][k] += e * 5;
                    next[x + 2][k] += e;
                }
                rgb[y * w + x] = (uint8_t)nearest[which];
            }
        }
    }
    free(shades);
    free(nearest);
    free(off);
    return ok;
}

// ---- the files ----------------------------------------------------------------------------------------------------------------
static void big_endian(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v; }
static void part(FILE *f, const char *kind, const uint8_t *data, uint32_t n) {
    uint8_t v[8];
    big_endian(v, n);
    memcpy(v + 4, kind, 4);
    fwrite(v, 1, 8, f);
    if (n) fwrite(data, 1, n, f);
    const uLong start = crc32(0, v + 4, 4);
    big_endian(v, (uint32_t)(n ? crc32(start, data, n) : start));            // (zlib's crc32 starts anew when it is given no data)
    fwrite(v, 1, 4, f);
}

// indexes: a byte for each pixel. clear: the first colour can't be seen
static bool png_write(const char *path, const uint8_t *indexes, int w, int h, uint8_t colors[COLORS][3], bool clear) {
    uLongf packed = compressBound((uLong)(w + 1) * (uLong)h);
    uint8_t *rows = malloc((size_t)(w + 1) * (size_t)h), *data = malloc(packed), head[13] = { 0 };
    bool ok = rows && data;
    if (ok) for (int y = 0; y < h; y++) { rows[y * (w + 1)] = 0; memcpy(rows + y * (w + 1) + 1, indexes + y * w, (size_t)w); }
    ok = ok && compress2(data, &packed, rows, (uLong)(w + 1) * (uLong)h, 6) == Z_OK;
    FILE *f = ok ? fopen(path, "wb") : NULL;
    if (f) {
        big_endian(head, (uint32_t)w);
        big_endian(head + 4, (uint32_t)h);
        head[8] = 8;                                                         // bits
        head[9] = 3;                                                         // with a palette
        fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        part(f, "IHDR", head, sizeof head);
        part(f, "PLTE", colors[0], COLORS * 3);
        if (clear) part(f, "tRNS", (const uint8_t *)"", 1);
        part(f, "IDAT", data, (uint32_t)packed);
        part(f, "IEND", NULL, 0);
        ok = !ferror(f);
        ok = !fclose(f) && ok;
    }
    free(rows);
    free(data);
    return f && ok;
}

static bool write_text(const char *path, const char *text) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;
    const bool ok = fputs(text, f) >= 0;
    return !fclose(f) && ok;
}

bool livearea_bubble(const char *file) {
    static uint8_t colors[COLORS][3];
    static uint8_t picture[BUBBLE * BUBBLE * 3];
    char path[400];
    Zip z;
    Splash donut;
    snprintf(path, sizeof path, "%s/app/files/core/core-large/1", plat_data_dir());
    if (!zip_open(&z, path)) return false;
    bool ok = splash_read(&donut, &z, "loading_donut.rgb");
    zip_close(&z);
    if (ok) {
        // On a sky, lighter downwards. The bubble is round: what is seen of the picture is the circle in it
        static const float up[3] = { 92, 186, 240 }, down[3] = { 190, 232, 252 };
        for (int i = 0; i < BUBBLE * BUBBLE; i++) for (int k = 0; k < 3; k++)
            picture[i * 3 + k] = (uint8_t)(up[k] + (down[k] - up[k]) * (float)(i / BUBBLE) / (BUBBLE - 1));
        const int wide = donut.w - donut.left, high = donut.h - donut.top;
        const float scale = (float)(wide > high ? wide : high) / DONUT;
        const int w = (int)((float)wide / scale + 0.5f), h = (int)((float)high / scale + 0.5f);
        put(picture, BUBBLE, BUBBLE, &donut, (float)donut.left, (float)donut.top, scale, (BUBBLE - w) / 2, (BUBBLE - h) / 2, w, h);
        ok = to_palette(picture, BUBBLE, BUBBLE, colors) && png_write(file, picture, BUBBLE, BUBBLE, colors, false);
    }
    free(donut.file);
    return ok;
}

bool livearea_make(const char *dir) {
    static const char page[] = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<livearea style=\"a1\" format-ver=\"01.00\" content-rev=\"2\">\n"
        "  <livearea-background>\n    <image>bg.png</image>\n  </livearea-background>\n  <gate>\n    <startup-image>startup.png</startup-image>\n  </gate>\n</livearea>\n";
    char path[400];
    uint8_t *picture = calloc(W * H, 3);
    bool ok = false;
    uint32_t *own = *g_own ? malloc((size_t)W * H * 4) : NULL;
    if (picture && own && pictures_fill(g_own, own, W, H)) {                 // the user's own picture, as it is
        for (size_t i = 0; i < (size_t)W * H; i++) for (int k = 0; k < 3; k++) picture[i * 3 + (size_t)k] = (uint8_t)(own[i] >> (8 * k));
        ok = true;
    } else {
        Zip z;
        Splash town, letters;
        snprintf(path, sizeof path, "%s/app/files/core/core-splashes-small/1", plat_data_dir());
        if (!zip_open(&z, path)) { free(picture); free(own); return false; }
        // The left part of Springfield, with the finger at the right, and the letters in the box with the start button
        ok = splash_read(&town, &z, "splashscreen.rgb") && picture;
        if (ok) put(picture, W, H, &town, 0, 0, (float)(town.h - 4) / H, 0, 0, W, H);  // (its last rows are half empty)
        free(town.file);
        ok = splash_read(&letters, &z, "lang_en.rgb") && ok;
        if (ok) {
            const float wide = (float)(letters.w - letters.left), high = (float)(letters.h - letters.top), scale = wide / ROOM_W > high / ROOM_H ? wide / ROOM_W : high / ROOM_H;
            const int w = (int)(wide / scale + 0.5f), h = (int)(high / scale + 0.5f);
            put(picture, W, H, &letters, (float)letters.left, (float)letters.top, scale, ROOM_X + (ROOM_W - w) / 2, ROOM_Y + (ROOM_H - h) / 2, w, h);
        }
        free(letters.file);
        zip_close(&z);
    }
    free(own);

    static uint8_t colors[COLORS][3];
    snprintf(path, sizeof path, "%s/bg.png", dir);
    ok = ok && to_palette(picture, W, H, colors) && mkdirs_for(path) && png_write(path, picture, W, H, colors, false);
    // The picture on the start button is empty: the page's own picture goes on behind it
    if (ok) memset(picture, 0, GATE_W * GATE_H);
    snprintf(path, sizeof path, "%s/startup.png", dir);
    ok = ok && png_write(path, picture, GATE_W, GATE_H, colors, true);
    snprintf(path, sizeof path, "%s/template.xml", dir);
    ok = ok && write_text(path, page);
    free(picture);
    return ok;
}

// It takes the Vita 5 s, once: a thread does it while the game starts. Settings belong to the thread that draws (settings.c), so the two take turns:
// first the files, then a note that the Vita is asked now (should it stop the app over it, then only once), then the Vita, then what it said.
typedef enum { NOTHING, MAKES, WAS_MADE, NO_PICTURE, IS_NOTED, WAS_TRIED } Step;
static Step g_step;
static int g_app, g_answer;
static uint64_t g_begun;
static char g_dir[300];
static Step step(void) { return __atomic_load_n(&g_step, __ATOMIC_ACQUIRE); }
static void next_step(Step s) { __atomic_store_n(&g_step, s, __ATOMIC_RELEASE); }

static void *work(void *unused) {
    (void)unused;
    plat_thread_is(THREAD_HELPS);
    char path[320];
    struct stat st;
    snprintf(path, sizeof path, "%s/template.xml", g_dir);                   // (the last one written)
    const bool there = g_answer == MADE && stat(path, &st) == 0;
    if (!there) { snprintf(path, sizeof path, "%s/bubble.png", plat_data_dir()); livearea_bubble(path); }
    if (!there && !livearea_make(g_dir)) { next_step(NO_PICTURE); return NULL; }
    next_step(WAS_MADE);
    while (step() == WAS_MADE) plat_sleep_ms(20);
    g_answer = plat_home_page(g_dir);
    next_step(WAS_TRIED);
    return NULL;
}

void livearea_prepare(void) {
    // Installing the app anew brings our own picture back, so what is kept is which installed app it was done for
    g_app = plat_app_stamp();
    static char one[500];
    g_name = pictures_one(one, sizeof one) ? strrchr(one, '/') + 1 : "";
    const bool same = !strcmp(settings_get("home-picture-of", ""), g_name);
    if (step() != NOTHING || (settings_number("home-picture", 0) == g_app + MADE && same)) return;
    snprintf(g_own, sizeof g_own, "%s", *g_name ? one : "");
    snprintf(g_dir, sizeof g_dir, "%s/app/livearea", plat_data_dir());
    g_answer = same ? settings_number("home-picture-made", 0) : 0;         // (0: the page is made again)
    g_begun = plat_ms();
    next_step(MAKES);
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 128 << 10);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, work, NULL)) next_step(NOTHING);
    pthread_attr_destroy(&a);
}

bool livearea_frame(void) {
    const Step now = step();
    if (now == WAS_MADE) {
        settings_set_number("home-picture-made", MADE);
        settings_set("home-picture-of", g_name);
        settings_set_number("home-picture", g_app + MADE);
        next_step(IS_NOTED);
    } else if (now == NO_PICTURE) {
        LOGW("home", "no title picture in the game's files, or no room for it: the page on the home screen stays as it is");
        next_step(NOTHING);
    } else if (now == WAS_TRIED) {
        if (g_answer < 0) {
            settings_set_number("home-picture", 0);
            LOGW("home", "the Vita did not take the page for the home screen: 0x%08x (tried again at the next start)", (unsigned)g_answer);
        } else LOGI("home", "the page on the home screen has the game's title picture now, after %u ms beside the loading", (unsigned)(plat_ms() - g_begun));
        next_step(NOTHING);
    }
    return step() != NOTHING;
}
