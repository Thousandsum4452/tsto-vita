// See draw.h.
#include "draw.h"
#include "../android/bionic.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

typedef struct { uint16_t at; uint8_t width, step; } Letter;
typedef struct { int n, height, row; const Letter *letter; const uint8_t *pixels; } Letters;      // 8 bits a pixel, or 32 for the buttons
typedef struct { uint8_t *data; struct { char name[8]; Sprite sprite; } sprites[8]; int n; } File;
static File g_main, g_look, g_card;              // ui.bin; the look that is chosen, and a card (their pictures only)
static Letters g_letters[2], g_keys[2];          // [TextSize]
enum { FIRST_KEY = 0x81 };

static void take(File *f, const char *name, int w, int h, const uint8_t *data) {
    static const struct { const char *name; Letters *to; int bytes; } letters[] = {
        { "small", &g_letters[SMALL_TEXT], 1 }, { "big", &g_letters[BIG_TEXT], 1 }, { "keysml", &g_keys[SMALL_TEXT], 4 }, { "keybig", &g_keys[BIG_TEXT], 4 } };
    for (int i = 0; i < 4; i++) {
        if (strcmp(name, letters[i].name)) continue;
        Letters *l = letters[i].to;
        *l = (Letters){ w, h, 0, (const Letter *)(const void *)data, data + (size_t)w * sizeof(Letter) };
        l->row = (l->letter[w - 1].at + l->letter[w - 1].width) * letters[i].bytes;
        return;
    }
    if (f->n == sizeof f->sprites / sizeof *f->sprites) return;
    snprintf(f->sprites[f->n].name, sizeof f->sprites[0].name, "%s", name);
    f->sprites[f->n++].sprite = (Sprite){ (const uint32_t *)(const void *)data, w, h };
}

static void forget(File *f) { heap_give(f->data); memset(f, 0, sizeof *f); }
static bool load(File *to, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    char magic[8];
    uint32_t size = 0;
    uint8_t *packed = NULL;
    long n = 0;
    bool ok = fread(magic, 1, 8, f) == 8 && !memcmp(magic, "TSTOui02", 8) && fread(&size, 4, 1, f) == 1 && size < (8u << 20) && !fseek(f, 0, SEEK_END) &&
              (n = ftell(f) - 12) > 0 && !fseek(f, 12, SEEK_SET) && (packed = malloc((size_t)n)) && fread(packed, 1, (size_t)n, f) == (size_t)n;
    fclose(f);
    forget(to);
    uLongf got = size;
    ok = ok && (to->data = heap_take(size)) && uncompress(to->data, &got, packed, (uLong)n) == Z_OK && got == size;
    free(packed);
    if (!ok) { forget(to); return false; }
    const uint8_t *p = to->data + 4;
    for (uint32_t left = *(const uint32_t *)(const void *)to->data; left; left--) {
        const uint32_t *h = (const uint32_t *)(const void *)(p + 8);         // width, height (of one, if there are several), bytes
        take(to, (const char *)p, (int)h[0], (int)h[1], p + 20);
        p += 20 + h[2];
    }
    return true;
}
bool draw_load(const char *path) {
    draw_unload();
    if (load(&g_main, path) && draw_sprite("player").pixels && g_letters[SMALL_TEXT].n && g_letters[BIG_TEXT].n && g_keys[SMALL_TEXT].n && g_keys[BIG_TEXT].n) return true;
    draw_unload();
    return false;
}
bool draw_look(const char *path) {
    forget(&g_look);
    return path && load(&g_look, path) && draw_sprite("tile").pixels;
}
void draw_card(const char *path) { forget(&g_card); if (path) load(&g_card, path); }
void draw_unload(void) {
    forget(&g_card);
    forget(&g_main);
    forget(&g_look);
    memset(g_letters, 0, sizeof g_letters);
    memset(g_keys, 0, sizeof g_keys);
}
Sprite draw_sprite(const char *name) {
    const File *const files[] = { &g_main, &g_look, &g_card };
    for (int k = 0; k < 3; k++) {
        const File *f = files[k];
        for (int i = 0; i < f->n; i++) if (!strcmp(f->sprites[i].name, name)) return f->sprites[i].sprite;
    }
    return (Sprite){ 0 };
}

static uint32_t *row_at(const Canvas *c, int y) { y += c->lower; return y >= 0 && y < c->h ? c->pixels + y * c->stride : NULL; }

// Premultiplied colours over what is there
static void lay(uint32_t *to, const uint32_t *from, int n) {
    for (int x = 0; x < n; x++) {
        const uint32_t c = from[x], a = c >> 24;
        if (a == 255) { to[x] = c; continue; }
        if (!a) continue;
        const uint32_t keep = 256 - a, rb = ((to[x] & 0xff00ff) * keep >> 8) & 0xff00ff, g = ((to[x] >> 8 & 0xff) * keep >> 8) & 0xff;
        to[x] = 0xff000000u | ((c & 0xffffff) + rb + (g << 8));
    }
}
void draw_picture(const Canvas *c, const Sprite *s, int x, int y) {
    const int left = x < 0 ? -x : 0, wide = (x + s->w > c->w ? c->w - x : s->w) - left;
    if (!s->pixels || wide <= 0) return;
    for (int k = 0; k < s->h; k++) {
        uint32_t *to = row_at(c, y + k);
        if (to) lay(to + x + left, s->pixels + k * s->w + left, wide);
    }
}

// Each column of it is as high as the way from `left` to `right` says; the colour of a point is the mean of four
void draw_tilted(const Canvas *c, const Sprite *s, int x, int middle, int w, float left, float right, int from, int to_x, int end, bool below) {
    if (!s->pixels || w < 2) return;
    for (int i = 0; i < w; i++) {
        if (x + i < from || x + i >= to_x) continue;
        const float half = left + (right - left) * (float)i / (float)(w - 1), top = (float)middle + (below ? half + 5 : -half), low = top + 2 * half;
        const int u0 = (i * 4 + 1) * s->w / (4 * w), u1 = (i * 4 + 3) * s->w / (4 * w);
        for (int y = (int)top; (float)y < low && y < end; y++) {
            uint32_t *to = row_at(c, y);
            if (!to) continue;
            const float in = (float)y + 0.5f - top, part = (float)y < top ? (float)y + 1 - top : (float)y + 1 > low ? low - (float)y : 1;       // (how much of the point its edge leaves)
            const float at = (below ? 2 * half - in : in) * (float)s->h / (2 * half), step = (float)s->h / (8 * half);
            int v0 = (int)(at - step), v1 = (int)(at + step);
            v0 = v0 < 0 ? 0 : v0 >= s->h ? s->h - 1 : v0;
            v1 = v1 < 0 ? 0 : v1 >= s->h ? s->h - 1 : v1;
            const uint32_t *a = s->pixels + v0 * s->w, *b = s->pixels + v1 * s->w, four[4] = { a[u0], a[u1], b[u0], b[u1] };
            uint32_t rb = 0, ga = 0;
            for (int q = 0; q < 4; q++) { rb += four[q] & 0xff00ff; ga += four[q] >> 8 & 0xff00ff; }
            rb = rb >> 2 & 0xff00ff;
            ga = ga >> 2 & 0xff00ff;
            // What the floor shows of it: less the further down
            const uint32_t keep = (uint32_t)((below ? 90 * (1 - in / (2 * half)) : 256) * part), color = (rb * keep >> 8 & 0xff00ff) | (ga * keep & 0xff00ff00);
            lay(to + x + i, &color, 1);
        }
    }
}

void draw_box(const Canvas *c, int x, int y, int w, int h, int r, uint32_t top, uint32_t end) {
    for (int k = 0; k < h; k++) {
        uint32_t *to = row_at(c, y + k), color = draw_mix(top, end, (unsigned)(h > 1 ? k * 255 / (h - 1) : 0));
        if (!to) continue;
        int dy = k < r ? r - k : k >= h - r ? k - (h - r) + 1 : 0, in = 0;
        if (dy) while ((r - in) * (r - in) + dy * dy > r * r + r) in++;
        for (int i = x + in; i < x + w - in; i++) to[i] = color;
        if (in && in < w / 2) { to[x + in - 1] = draw_mix(to[x + in - 1], color, 110); to[x + w - in] = draw_mix(to[x + w - in], color, 110); }
    }
}

static const Letter *key_of(const Letters *k, unsigned char ch) { return ch >= FIRST_KEY && ch - FIRST_KEY < k->n ? &k->letter[ch - FIRST_KEY] : NULL; }
static const Letter *letter(const Letters *l, unsigned char ch) { return &l->letter[ch >= 32 && ch - 32 < l->n ? ch - 32 : '?' - 32]; }
static const Letter *either(TextSize size, unsigned char ch) { const Letter *k = key_of(&g_keys[size], ch); return k ? k : letter(&g_letters[size], ch); }

int draw_width(TextSize size, const char *s) {
    int w = 0;
    if (g_main.data) for (; *s; s++) w += either(size, (unsigned char)*s)->step;
    return w;
}
void draw_text(const Canvas *c, TextSize size, int x, int y, int h, const char *s, uint32_t color, int room) {
    const Letters *l = &g_letters[size], *keys = &g_keys[size];
    if (!g_main.data) return;
    const bool cut = draw_width(size, s) > room;
    int stop = x + room - (cut ? 3 * letter(l, '.')->step : 0);
    for (const char *dots = NULL; *s; s++) {
        const Letter *k = key_of(keys, (unsigned char)*s), *a = k ? k : letter(l, (unsigned char)*s);
        if (!dots && x + a->step > stop) { s = dots = "..."; k = NULL; a = letter(l, '.'); stop += 100; }
        const Letters *from = k ? keys : l;
        const int top = y + (h - from->height) / 2;
        for (int r = 0; r < from->height; r++) {
            uint32_t *to = row_at(c, top + r);
            const uint8_t *row = from->pixels + r * from->row;
            if (!to) continue;
            if (k) lay(to + x, (const uint32_t *)(const void *)row + k->at, k->width);
            else for (int i = 0; i < a->width; i++) if (row[a->at + i]) to[x + i] = draw_mix(to[x + i], color, row[a->at + i]);
        }
        x += a->step;
    }
}
