// See overlay.h. The finished picture is in video memory, which is slow to read: so the frame is only written, the line of tips is made
// in ordinary memory first (once, when it changes) and then copied, and only the pointer is mixed with what is behind it.
#include "overlay.h"
#include "../platform/platform.h"
#include <string.h>

enum { TIPS_W = 720, TIPS_H = 38, EDGE = 12, CROSS_W = 96, CROSS_H = 2 * CROSS_W, KEY = 30 };
static const uint32_t INK = RGB(24, 26, 40), PAPER = RGB(238, 246, 251), YELLOW = RGB(255, 214, 38), WHITE = 0xffffffff, NOTHING = 0;

// Two of each: the one that is not being shown is written, so no lock is needed
static struct { PadView view; int game_w, game_h, tips; } g_shown[2];        // tips: which of the two below, or -1
static struct { uint32_t pixels[TIPS_W * TIPS_H]; int w; PadView of; } g_tips[2];
static int g_now, g_tips_now;

static const char *const g_keys[PAD_BUTTONS] = { UI_DPAD, UI_DPAD, UI_DPAD, UI_DPAD, UI_CROSS, UI_CIRCLE, UI_SQUARE, UI_TRIANGLE, UI_L, UI_R, UI_SELECT, UI_START };
static bool same_tips(const PadView *a, const PadView *b) {
    if (a->tip_count != b->tip_count) return false;
    for (int i = 0; i < a->tip_count; i++) if (a->tips[i].button != b->tips[i].button || strcmp(a->tips[i].text, b->tips[i].text)) return false;
    return true;
}
static void make_tips(int k, const PadView *v) {
    const Canvas c = { g_tips[k].pixels, TIPS_W, TIPS_W, TIPS_H, 0 };
    int w = EDGE;
    for (int i = 0; i < v->tip_count; i++) w += draw_width(SMALL_TEXT, g_keys[v->tips[i].button]) + 5 + draw_width(SMALL_TEXT, v->tips[i].text) + EDGE;
    if (w > TIPS_W) w = TIPS_W;
    memset(g_tips[k].pixels, 0, sizeof g_tips[k].pixels);
    draw_box(&c, 0, 0, w, TIPS_H, 12, INK, INK);
    draw_box(&c, 2, 2, w - 4, TIPS_H - 4, 10, PAPER, PAPER);
    for (int i = 0, x = EDGE; i < v->tip_count; i++) {
        const char *key = g_keys[v->tips[i].button];
        draw_text(&c, SMALL_TEXT, x, 0, TIPS_H, key, INK, w - x);
        x += draw_width(SMALL_TEXT, key) + 5;
        if (x >= w - EDGE) break;
        draw_text(&c, SMALL_TEXT, x, 0, TIPS_H, v->tips[i].text, INK, w - x);
        x += draw_width(SMALL_TEXT, v->tips[i].text) + EDGE;
    }
    g_tips[k].w = w;
    g_tips[k].of = *v;
}

void overlay_show(const PadView *v, int game_w, int game_h, bool tips) {
    const int next = !g_now;
    g_shown[next].view = *v;
    g_shown[next].game_w = game_w;
    g_shown[next].game_h = game_h;
    g_shown[next].tips = -1;
    if (tips && v->tip_count) {
        if (!same_tips(v, &g_tips[g_tips_now].of)) make_tips(g_tips_now = !g_tips_now, v);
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
static void show_sign(const Canvas *c, PadButton b, int x, int y) {
    if (b == PAD_NONE) return;
    const char *key = g_keys[b];
    const int w = draw_width(SMALL_TEXT, key);
    if (x + w / 2 + 4 > c->w) x = c->w - w / 2 - 4;                          // (at the edge of the screen: text isn't cut off at the sides)
    if (x - w / 2 >= 0) draw_text(c, SMALL_TEXT, x - w / 2, y - TIPS_H / 2, TIPS_H, key, INK, w);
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
    for (size_t i = 0; i < sizeof v->sign / sizeof *v->sign; i++) if (v->sign[i].on) show_sign(&screen, v->sign[i].button, v->sign[i].x * w / game_w, v->sign[i].y * h / game_h);
    if (v->what == VIEW_FRAME) {
        static const int8_t beat[8] = { 0, 0, 0, 1, 1, 1, 1, 0 };            // it breathes a little, so that it is seen
        const int out = 4 + beat[plat_ms() / 90 % 8];
        frame(pixels, stride, w, h, v->x * w / game_w - out, v->y * h / game_h - out, (v->x + v->w) * w / game_w + out, (v->y + v->h) * h / game_h + out);
    } else if (v->what == VIEW_POINTER) {
        const Canvas c = { pixels, stride, w, h, 0 };
        const Sprite s = draw_sprite("pointer");
        draw_picture(&c, &s, v->x * w / game_w - s.w / 2, v->y * h / game_h - s.h / 2);
    }
    if (tips < 0 || g_tips[tips].w > w || TIPS_H > h) return;
    const int left = (w - g_tips[tips].w) / 2;
    for (int y = 0; y < TIPS_H; y++) {
        const uint32_t *from = g_tips[tips].pixels + y * TIPS_W;
        uint32_t *to = pixels + (y + 2) * stride + left;
        int in = 0, end = g_tips[tips].w;
        while (in < end && from[in] == NOTHING) in++;
        while (end > in && from[end - 1] == NOTHING) end--;
        memcpy(to + in, from + in, (size_t)(end - in) * 4);
    }
}
