// See overlay.h. The finished picture is in video memory, which is slow to read: so the frame is only written, the line of tips is made
// in ordinary memory first (once, when it changes) and then copied, and only the pointer is mixed with what is behind it.
#include "overlay.h"
#include "../platform/platform.h"
#include <string.h>

enum { TIPS_W = 720, TIPS_H = 38, EDGE = 12, CROSS_W = 96, CROSS_H = 2 * CROSS_W, KEY = 30, SIGN = 34, SIGN_USUAL = 17, LINE_USUAL = 27, FROM_BELOW = 5 };         // SIGN_USUAL, LINE_USUAL: how high they are when the game's buttons have their usual size
static const uint32_t INK = RGB(24, 26, 40), YELLOW = RGB(255, 214, 38), WHITE = 0xffffffff, NOTHING = 0;

// Two of each: the one that is not being shown is written, so no lock is needed
static struct { PadView view; int game_w, game_h, tips; } g_shown[2];        // tips: which of the two below, or -1
static struct { uint32_t pixels[TIPS_W * TIPS_H]; int w, h; PadView of; } g_tips[2];
static int g_now, g_tips_now;

static const char *const g_keys[PAD_BUTTONS] = { UI_DPAD, UI_DPAD, UI_DPAD, UI_DPAD, UI_CROSS, UI_CIRCLE, UI_SQUARE, UI_TRIANGLE, UI_L, UI_R, UI_SELECT, UI_START };
static bool same_tips(const PadView *a, const PadView *b) {
    if (a->tip_count != b->tip_count || a->in_window != b->in_window || a->size < b->size || a->size > b->size) return false;
    for (int i = 0; i < a->tip_count; i++) if (a->tips[i].button != b->tips[i].button || strcmp(a->tips[i].text, b->tips[i].text)) return false;
    return true;
}
// The same picture, smaller: each point is what lies in its part of the large one
static void shrink(uint32_t *to, int to_stride, int tw, int th, const uint32_t *from, int stride, int w, int h) {
    for (int y = 0; y < th; y++) for (int x = 0; x < tw; x++) {
        const int x0 = x * w * 16 / tw, x1 = (x + 1) * w * 16 / tw, y0 = y * h * 16 / th, y1 = (y + 1) * h * 16 / th;                    // in sixteenths
        uint32_t sum[4] = { 0 }, all = 0;
        for (int j = y0 / 16; j * 16 < y1 && j < h; j++) for (int i = x0 / 16; i * 16 < x1 && i < w; i++) {
            const int left = i * 16 > x0 ? i * 16 : x0, right = i * 16 + 16 < x1 ? i * 16 + 16 : x1, top = j * 16 > y0 ? j * 16 : y0, low = j * 16 + 16 < y1 ? j * 16 + 16 : y1;
            const uint32_t part = (uint32_t)((right - left) * (low - top)), p = from[j * stride + i];
            for (int c = 0; c < 4; c++) sum[c] += (p >> 8 * c & 255) * part;
            all += part;
        }
        uint32_t p = 0;
        for (int c = 0; c < 4 && all; c++) p |= (sum[c] + all / 2) / all << 8 * c;
        to[y * to_stride + x] = p;
    }
}
static void make_line(int k, const PadView *v) { // what the buttons do, in the way of the game's windows: dark, with white letters
    static uint32_t large[TIPS_W * TIPS_H];
    const uint32_t dark = RGB(20, 20, 22);
    const Canvas c = { large, TIPS_W, TIPS_W, TIPS_H, 0 };
    int w = EDGE;
    for (int i = 0; i < v->tip_count; i++) w += draw_width(SMALL_TEXT, g_keys[v->tips[i].button]) + (*v->tips[i].text ? 6 + draw_width(SMALL_TEXT, v->tips[i].text) + 2 * EDGE : 4);
    w -= EDGE;
    if (w > TIPS_W) w = TIPS_W;
    for (int i = 0; i < TIPS_W * TIPS_H; i++) large[i] = dark;
    for (int i = 0, x = EDGE; i < v->tip_count && x < w - EDGE; i++) {
        const char *key = g_keys[v->tips[i].button], *text = v->tips[i].text;
        const int wide = draw_width(SMALL_TEXT, key);
        draw_text(&c, SMALL_TEXT, x, 0, TIPS_H, key, WHITE, w - x);
        if (v->tips[i].button <= PAD_LEFT)       // (the D-pad is black: brighter here)
            for (int q = 0; q < TIPS_H; q++) for (int p = x; p < x + wide && p < w; p++) {
                uint32_t *at = &large[q * TIPS_W + p];
                if (*at == dark) continue;
                uint32_t bright = 0xff000000u;
                for (int bits = 0; bits < 24; bits += 8) bright |= (95 + (*at >> bits & 255) * 160 / 255) << bits;
                *at = bright;
            }
        x += wide + (*text ? 6 : 4);
        draw_text(&c, SMALL_TEXT, x, 0, TIPS_H, text, WHITE, w - x);
        x += *text ? draw_width(SMALL_TEXT, text) + 2 * EDGE : 0;
    }
    int h = (int)((float)LINE_USUAL * v->size + 0.5f);
    if (h > TIPS_H) h = TIPS_H;
    if (h < 16) h = 16;
    w = w * h / TIPS_H;
    memset(g_tips[k].pixels, 0, sizeof g_tips[k].pixels);
    shrink(g_tips[k].pixels, TIPS_W, w, h, large, TIPS_W, w * TIPS_H / h, TIPS_H);
    static const int8_t round[4] = { 4, 2, 1, 1 };                           // its corners
    for (int y = 0; y < 4; y++) for (int x = 0; x < round[y]; x++) {
        uint32_t *up = g_tips[k].pixels + y * TIPS_W, *low = g_tips[k].pixels + (h - 1 - y) * TIPS_W;
        up[x] = up[w - 1 - x] = low[x] = low[w - 1 - x] = NOTHING;
    }
    g_tips[k].w = w;
    g_tips[k].h = h;
    g_tips[k].of = *v;
}
void overlay_show(const PadView *v, int game_w, int game_h, bool tips) {
    const int next = !g_now;
    g_shown[next].view = *v;
    g_shown[next].game_w = game_w;
    g_shown[next].game_h = game_h;
    g_shown[next].tips = -1;
    if ((tips || v->in_window) && v->tip_count) {
        if (!same_tips(v, &g_tips[g_tips_now].of)) make_line(g_tips_now = !g_tips_now, v);
        g_shown[next].tips = g_tips_now;
    }
    __atomic_store_n(&g_now, next, __ATOMIC_RELEASE);
}

// ---- what is ours in the cross: "collect", in the way of the game's own buttons, and the D-pad in the middle ------------------------------
static struct { uint32_t pixels[CROSS_W * CROSS_H]; int w, h, step; } g_cross[2];                       // [1]: while it collects
static Sprite g_money;
void overlay_money(const uint32_t *pixels, int w, int h) { g_money = (Sprite){ pixels, w, h }; }
static void make_cross(int size, int step) {     // on the real screen. For the thread that shows the picture only
    static uint32_t key[KEY * KEY];
    const Sprite icon = g_money;
    if (size > CROSS_W) size = CROSS_W;
    if (step + size > CROSS_H) step = CROSS_H - size;
    for (int on = 0; on < 2; on++) {
        uint32_t *out = g_cross[on].pixels;
        memset(out, 0, sizeof g_cross[on].pixels);
        const float middle = (float)size / 2, round = (float)size * 0.1f, ring = (float)size * 0.41f;
        for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
            // How much of the point is in the tile, and in the round part of it: by the distance to the edge
            const float px = (float)x + 0.5f - middle, py = (float)y + 0.5f - middle, ax = (px < 0 ? -px : px) - middle + round, ay = (py < 0 ? -py : py) - middle + round;
            const float qx = ax > 0 ? ax : 0, qy = ay > 0 ? ay : 0;
            const float corner = round * round - qx * qx - qy * qy, in = corner / (2 * round) + 0.5f, circle = (ring * ring - px * px - py * py) / (2 * ring) + 0.5f;
            const float tile = in < 0 ? 0 : in > 1 ? 1 : in, disc = circle < 0 ? 0 : circle > 1 ? 1 : circle;
            const uint32_t a = (uint32_t)((on ? 235 : 178) * tile), grey = (uint32_t)((on ? 0 : 58) * disc * tile);
            out[y * CROSS_W + x] = on ? a << 24 | (uint32_t)(38 * tile) << 16 | (uint32_t)(196 * tile) << 8 | a : a << 24 | grey << 16 | grey << 8 | grey;
        }
        if (icon.pixels) {                       // as large as the game shows its icons
            const float scale = (float)size * 0.72f / (float)(icon.w > icon.h ? icon.w : icon.h);
            const int w = (int)((float)icon.w * scale), h = (int)((float)icon.h * scale), left = (size - w) / 2, top = (size - h) / 2;
            for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
                const float fx = ((float)x + 0.5f) / scale - 0.5f, fy = ((float)y + 0.5f) / scale - 0.5f;
                const int x0 = fx < 0 ? 0 : (int)fx, y0 = fy < 0 ? 0 : (int)fy, x1 = x0 + 1 < icon.w ? x0 + 1 : x0, y1 = y0 + 1 < icon.h ? y0 + 1 : y0;
                const unsigned ux = fx < 0 ? 0 : (unsigned)((fx - (float)x0) * 256), uy = fy < 0 ? 0 : (unsigned)((fy - (float)y0) * 256);
                const uint32_t p[4] = { icon.pixels[y0 * icon.w + x0], icon.pixels[y0 * icon.w + x1], icon.pixels[y1 * icon.w + x0], icon.pixels[y1 * icon.w + x1] };
                const unsigned k[4] = { (256 - ux) * (256 - uy), ux * (256 - uy), (256 - ux) * uy, ux * uy };
                uint32_t c = 0, *to = &out[(top + y) * CROSS_W + left + x];
                for (int s = 0; s < 32; s += 8) { unsigned v = 0; for (int i = 0; i < 4; i++) v += (p[i] >> s & 255) * k[i]; c |= (v >> 16) << s; }
                uint32_t mixed = 0;
                for (int s = 0; s < 32; s += 8) { const uint32_t v = (c >> s & 255) + (*to >> s & 255) * (255 - (c >> 24)) / 255; mixed |= (v > 255 ? 255 : v) << s; }
                *to = mixed;
            }
        }
        // The D-pad, from the letters: on black, and black counts for nothing after that
        memset(key, 0, sizeof key);
        const Canvas c = { key, KEY, KEY, KEY, 0 };
        draw_text(&c, SMALL_TEXT, (KEY - draw_width(SMALL_TEXT, UI_DPAD)) / 2, 0, KEY, UI_DPAD, WHITE, KEY);
        for (int y = 0; y < KEY; y++) for (int x = 0; x < KEY; x++) if (key[y * KEY + x]) out[(step + (size - KEY) / 2 + y) * CROSS_W + (size - KEY) / 2 + x] = key[y * KEY + x] | 0xff000000u;
        g_cross[on].w = size;
        g_cross[on].step = step;
        g_cross[on].h = step + size;
    }
}
// A tile in the way of the game's: the button that is held, and below it the D-pad. Yellow while it is held
static void make_edit(uint32_t *out, int size, PadButton button, bool held) {
    static uint32_t text[CROSS_W * CROSS_W];
    const float middle = (float)size / 2, round = (float)size * 0.12f;
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) {
        const float px = (float)x + 0.5f - middle, py = (float)y + 0.5f - middle, ax = (px < 0 ? -px : px) - middle + round, ay = (py < 0 ? -py : py) - middle + round;
        const float qx = ax > 0 ? ax : 0, qy = ay > 0 ? ay : 0, in = (round * round - qx * qx - qy * qy) / (2 * round) + 0.5f, tile = in < 0 ? 0 : in > 1 ? 1 : in;
        const uint32_t a = (uint32_t)((held ? 235 : 178) * tile);
        out[y * size + x] = held ? a << 24 | (uint32_t)(38 * tile) << 16 | (uint32_t)(196 * tile) << 8 | a : a << 24;
    }
    memset(text, 0, sizeof text);
    const Canvas c = { text, CROSS_W, size, size, 0 };
    const char *const line[2] = { g_keys[button], UI_DPAD };
    for (int i = 0; i < 2; i++) {
        const int w = draw_width(SMALL_TEXT, line[i]);
        draw_text(&c, SMALL_TEXT, (size - w) / 2, i ? size / 2 - 2 : 0, size / 2 + 2, line[i], WHITE, size);
    }
    for (int y = 0; y < size; y++) for (int x = 0; x < size; x++) if (text[y * CROSS_W + x]) out[y * size + x] = text[y * CROSS_W + x] | 0xff000000u;
}
// A button of the Vita, as large as fits the game's buttons. It is drawn on black and on white: the difference says how much of what is behind it can be seen
static void show_sign(const Canvas *c, PadButton b, int x, int y, float size) {
    static struct { uint32_t pixels[SIGN * SIGN]; int size; } made[PAD_BUTTONS];
    static uint32_t on[2][SIGN * SIGN];
    if (b == PAD_NONE) return;
    int s = (int)((float)SIGN_USUAL * size + 0.5f);
    s = s < 10 ? 10 : s > SIGN ? SIGN : s;
    if (made[b].size != s) {
        const char *key = g_keys[b];
        const int w = draw_width(SMALL_TEXT, key), side = w > SIGN ? SIGN : w;
        for (int k = 0; k < 2; k++) {
            const Canvas to = { on[k], SIGN, SIGN, SIGN, 0 };
            for (int i = 0; i < SIGN * SIGN; i++) on[k][i] = k ? WHITE : 0xff000000u;
            draw_text(&to, SMALL_TEXT, (SIGN - side) / 2, 0, SIGN, key, INK, side);
        }
        for (int i = 0; i < SIGN * SIGN; i++) {
            int seen = 0;
            for (int k = 0; k < 24; k += 8) seen += (int)(on[1][i] >> k & 255) - (int)(on[0][i] >> k & 255);
            const uint32_t alpha = 255 - (uint32_t)(seen < 0 ? 0 : seen / 3);
            on[0][i] = alpha ? (on[0][i] & 0xffffffu) | alpha << 24 : 0;
        }
        const int edge = (SIGN - side) / 2;      // (nothing but the round part)
        shrink(made[b].pixels, s, s, s, on[0] + edge * SIGN + edge, SIGN, side, side);
        made[b].size = s;
    }
    const Sprite sprite = { made[b].pixels, s, s };
    x -= s / 2;
    y -= s / 2;
    if (x + s > c->w) x = c->w - s;
    if (y + s > c->h) y = c->h - s;
    draw_picture(c, &sprite, x < 0 ? 0 : x, y < 0 ? 0 : y);
}

static void frame(uint32_t *pixels, int stride, int w, int h, int x0, int y0, int x1, int y1) {
    enum { R = 7 };
    // From the outside in: a dark line, a wide bright one, a dark one
    for (int ring = 0; ring < 5; ring++, x0++, y0++, x1--, y1--) {
        const uint32_t color = ring == 0 || ring == 4 ? INK : YELLOW;
        const int r = R - ring > 1 ? R - ring : 1;
        for (int side = 0; side < 2; side++) {
            const int y = side ? y1 - 1 : y0, x = side ? x1 - 1 : x0;
            if (y >= 0 && y < h) for (int i = x0 + r < 0 ? 0 : x0 + r; i < x1 - r && i < w; i++) pixels[y * stride + i] = color;
            if (x >= 0 && x < w) for (int i = y0 + r < 0 ? 0 : y0 + r; i < y1 - r && i < h; i++) pixels[i * stride + x] = color;
        }
        for (int k = 0; k < r; k++) {            // the corners, cut off: two pixels of each row, so that no hole is left
            const int in = r - 1 - k;
            for (int c = 0; c < 4; c++) {
                const int y = c & 1 ? y1 - 1 - k : y0 + k, x = c & 2 ? x1 - 1 - in : x0 + in;
                for (int i = 0; i < 2; i++) { const int xx = c & 2 ? x - i : x + i; if (y >= 0 && y < h && xx >= 0 && xx < w) pixels[y * stride + xx] = color; }
            }
        }
    }
}

void overlay_draw(uint32_t *pixels, int stride, int w, int h) {
    const int now = __atomic_load_n(&g_now, __ATOMIC_ACQUIRE);
    const PadView *v = &g_shown[now].view;
    const int game_w = g_shown[now].game_w, game_h = g_shown[now].game_h, tips = g_shown[now].tips;
    if (!game_w || !game_h) return;
    const Canvas screen = { pixels, stride, w, h, 0 };
    if (v->cross) {
        const int size = v->cross_size * w / game_w, step = v->cross_step * h / game_h;
        if (g_cross[0].w != (size > CROSS_W ? CROSS_W : size) || !g_cross[0].h) make_cross(size, step);
        const Sprite s = { g_cross[v->collecting].pixels, CROSS_W, g_cross[0].h };
        draw_picture(&screen, &s, v->cross_x * w / game_w, v->cross_y * h / game_h);
    }
    if (v->edit_size) {                          // the edit mode's cross: its middle says that this button and the D-pad belong together
        static struct { Sprite s; PadButton of; int size; bool held; } made;
        static uint32_t room[CROSS_W * CROSS_W];
        const int size = v->edit_size * w / game_w > CROSS_W ? CROSS_W : v->edit_size * w / game_w;
        if (made.size != size || made.of != v->edit_button || made.held != v->edit_held) {
            make_edit(room, size, v->edit_button, v->edit_held);
            made.s = (Sprite){ room, size, size };
            made.of = v->edit_button; made.size = size; made.held = v->edit_held;
        }
        draw_picture(&screen, &made.s, v->edit_x * w / game_w, v->edit_y * h / game_h);
    }
    for (size_t i = 0; i < sizeof v->sign / sizeof *v->sign; i++) if (v->sign[i].on) show_sign(&screen, v->sign[i].button, v->sign[i].x * w / game_w, v->sign[i].y * h / game_h, v->size);
    if (v->what == VIEW_FRAME) {
        static const int8_t beat[8] = { 0, 0, 0, 1, 1, 1, 1, 0 };            // it breathes a little, so that it is seen
        const int out = 4 + beat[plat_ms() / 90 % 8];
        frame(pixels, stride, w, h, v->x * w / game_w - out, v->y * h / game_h - out, (v->x + v->w) * w / game_w + out, (v->y + v->h) * h / game_h + out);
    } else if (v->what == VIEW_POINTER) {
        const Canvas c = { pixels, stride, w, h, 0 };
        const Sprite s = draw_sprite("pointer");
        draw_picture(&c, &s, v->x * w / game_w - s.w / 2, v->y * h / game_h - s.h / 2);
    }
    if (tips < 0 || g_tips[tips].w > w || g_tips[tips].h + FROM_BELOW > h) return;
    const int left = (w - g_tips[tips].w) / 2, top = v->in_window && !v->at_top ? h - g_tips[tips].h - FROM_BELOW : 2;
    for (int y = 0; y < g_tips[tips].h; y++) {
        const uint32_t *from = g_tips[tips].pixels + y * TIPS_W;
        uint32_t *to = pixels + (y + top) * stride + left;
        int in = 0, end = g_tips[tips].w;
        while (in < end && from[in] == NOTHING) in++;
        while (end > in && from[end - 1] == NOTHING) end--;
        memcpy(to + in, from + in, (size_t)(end - in) * 4);
    }
}
