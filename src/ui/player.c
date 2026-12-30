// See player.h. The player itself and the letters come from ui/ui.bin (tools/ui/make_ui.py draws them), the other looks from files of their own
// (tools/ui/make_looks.py); the list is drawn here.
#include "player.h"
#include "card.h"
#include "../android/bionic.h"
#include <stdio.h>
#include <string.h>

static const uint32_t INK = RGB(24, 26, 40), WHITE = RGB(255, 255, 255);
typedef struct { int x, y, w, h; } Area;
typedef struct {
    const char *name, *file;                     // without a "back" in it: "player" in ui.bin
    int x, y;                                    // where its picture is
    Area screen, foot;                           // foot: for the keys and the line of help
    int head, shown, radius;                     // the height of its title, 0: that is somewhere else; rows; the screen's corners
    int knob_x, knob_y, knob_r;
    int tile, pick_in, pick_r;                   // the size of the signs, 0: none; how far in, and how round, the row that is picked is
    uint32_t ink, paper, stripe, soft, line, head_top, head_end, pick_top, pick_end, trough;
    bool flow, window;                           // covers to flip through; a window with a dock
} Look;
static const Look g_looks[UI_LOOKS] = {
    { "Player", "icons.bin", 124, 0, { 162, 184, 477, 318 }, { 162, 462, 477, 40 }, 36, 5, 8, 738, 305, 77, 40, 0, 0,
      RGB(24, 26, 40), RGB(238, 246, 251), RGB(238, 246, 251), RGB(96, 112, 136), RGB(208, 222, 233), RGB(250, 252, 254), RGB(190, 208, 224), RGB(98, 178, 246), RGB(24, 104, 206), RGB(190, 208, 224), false, false },
    { "Donut player", "donut.bin", 40, 0, { 98, 104, 466, 336 }, { 98, 400, 466, 40 }, 40, 5, 20, 738, 268, 142, 40, 7, 16,
      RGB(24, 22, 38), RGB(255, 248, 234), RGB(255, 248, 234), RGB(122, 106, 84), RGB(240, 224, 192), RGB(255, 242, 214), RGB(255, 217, 160), RGB(255, 159, 206), RGB(240, 85, 156), RGB(244, 222, 182), false, false },
    { "Album covers", "covers.bin", 36, 0, { 84, 88, 590, 368 }, { 84, 416, 590, 40 }, 40, 5, 0, 794, 240, 82, 36, 0, 0,
      RGB(255, 255, 255), 0, 0, RGB(170, 180, 221), RGB(66, 72, 112), 0, 0, RGB(255, 170, 92), RGB(236, 108, 40), RGB(70, 76, 120), true, false },
    { "Cartoon desktop", "desktop.bin", 0, 0, { 158, 94, 388, 274 }, { 158, 380, 644, 40 }, 0, 6, 14, 0, 0, 0, 36, 0, 0,
      RGB(24, 22, 38), RGB(255, 248, 226), RGB(255, 237, 189), RGB(122, 106, 74), RGB(214, 190, 140), 0, 0, RGB(255, 150, 200), RGB(255, 112, 180), RGB(244, 222, 170), false, true },
};
static const Look *g = &g_looks[0];
static char g_folder[80], g_tiles_file[300];
static uint8_t *g_tiles;                         // UiTiles and what comes after it; NULL: the drawn signs

void player_files(const char *folder) { snprintf(g_folder, sizeof g_folder, "%s", folder); }
const char *player_look_name(int look) { return look >= 0 && look < UI_LOOKS ? g_looks[look].name : ""; }
void player_icons(const char *file) { snprintf(g_tiles_file, sizeof g_tiles_file, "%s", file); }
static void read_tiles(bool wanted) {
    if (g_tiles) heap_give(g_tiles);
    g_tiles = NULL;
    FILE *f = wanted && *g_tiles_file ? fopen(g_tiles_file, "rb") : NULL;
    if (!f) return;
    enum { SIZE = sizeof(UiTiles) + (UI_GAME_ICONS - 1) * UI_TILE_W * UI_TILE_H * 4 };
    uint8_t *data = heap_take(SIZE);
    const UiTiles *t = (const UiTiles *)(const void *)data;
    if (data && fread(data, 1, SIZE, f) == SIZE && !memcmp(t->magic, UI_TILES_MAGIC, 8) && t->n == UI_GAME_ICONS - 1) g_tiles = data;
    else if (data) heap_give(data);
    fclose(f);
}
static const uint32_t *tile_of(int icon) {       // NULL: there is none
    if (!g_tiles || icon <= UI_NO_ICON || icon >= UI_GAME_ICONS || !((const UiTiles *)(const void *)g_tiles)->there[icon - 1]) return NULL;
    return (const uint32_t *)(const void *)(g_tiles + sizeof(UiTiles)) + (icon - 1) * UI_TILE_W * UI_TILE_H;
}
static int tile_w(void) { return g_tiles ? UI_TILE_W : g->tile; }
static float g_flow;                             // which cover is in the middle just now
static bool g_flows;
bool player_look(int look) {
    char path[120];
    g_flows = false;
    g = &g_looks[0];
    if (look >= UI_LOOKS) look = 0;
    read_tiles(!look);
    if (look < 0) return draw_look(NULL);
    snprintf(path, sizeof path, "%s%s", g_folder, g_looks[look].file);
    if (draw_look(path)) { g = &g_looks[look]; return true; }
    snprintf(path, sizeof path, "%s%s", g_folder, g_looks[0].file);
    if (look) draw_look(path);
    return !look;                                // (without its signs the first one is still a menu)
}
static bool is_flow(const UiView *v) { return g->flow && v->n && v->row[0].icon; }
bool player_sideways(const UiView *v) { return v->card || is_flow(v); }
void player_card(bool there) {
    char path[120];
    snprintf(path, sizeof path, "%scard.bin", g_folder);
    draw_card(there ? path : NULL);
}
bool player_moves(void) { return g_flows; }

static Canvas g_to;
static void box(int x, int y, int w, int h, int r, uint32_t top, uint32_t end) { draw_box(&g_to, x, y, w, h, r, top, end); }
static void text(TextSize size, int x, int y, int h, const char *s, uint32_t color, int room) { draw_text(&g_to, size, x, y, h, s, color, room); }
static void outlined(TextSize size, int x, int y, int h, const char *s, int room) {
    for (int i = 0; i < 9; i++) if (i != 4) text(size, x + (i % 3 - 1) * 2, y + (i / 3 - 1) * 2, h, s, INK, room);
    text(size, x, y, h, s, WHITE, room);
}
// Text in the middle of an area, or as much of it as there is room for
static void middle(TextSize size, Area a, const char *s, uint32_t color, int room) {
    int w = draw_width(size, s);
    if (w > room) w = room;
    text(size, a.x + (a.w - w) / 2, a.y, a.h, s, color, w);
}
static void sign(const char *size, int icon, int x, int y) {                 // x, y: its middle
    Sprite s = draw_sprite(size);
    if (!s.pixels || icon <= UI_NO_ICON || icon >= UI_ICONS) return;
    s.pixels += (icon - 1) * s.w * s.h;
    draw_picture(&g_to, &s, x - s.w / 2, y - s.h / 2);
}
static int icon_of(const UiView *v) { const int k = v->n ? v->row[v->at - v->from].icon : 0; return k ? k : v->icon ? v->icon : UI_TOWN; }
static int icon_in_dock(const UiView *v) { return v->main ? icon_of(v) : v->icon; }

// ---- where things are --------------------------------------------------------------------------------------------------------
static Area screen_of(const UiView *v) {         // (a window without a list has all its room for one thing)
    Area a = g->screen;
    if (g->window && !v->n) a.w = g->foot.w;
    return a;
}
static int row_h(void) { return (g->screen.h - g->head - (g->window ? 0 : g->foot.h)) / g->shown; }
static int first_shown(const UiView *v) {
    int first = v->at - g->shown / 2;
    if (first > v->n - g->shown) first = v->n - g->shown;
    return first < 0 ? 0 : first;
}
static int key_x(int i) { return g->foot.x + 6 + i * ((g->foot.w - 12) / UI_KEYS); }
static int key_w(void) { return (g->foot.w - 12) / UI_KEYS - 6; }
// The dock: the signs of the main page side by side, the one that is picked is bigger. Other pages show it as it was
enum { DOCK = 40, DOCK_BIG = 58, DOCK_FOOT = UI_H - 21 };
static struct { int icon[UI_ROWS], n; } g_dock;
static void learn_dock(const UiView *v) {
    if (!v->n || !v->main) return;
    g_dock.n = v->n;
    for (int i = 0; i < v->n; i++) g_dock.icon[i] = v->row[i].icon;
}
static int dock_of(int icon) { for (int i = 0; i < g_dock.n; i++) if (g_dock.icon[i] == icon) return i; return -1; }
static int dock_x(int i, int at) {               // its middle
    const int gap = g_dock.n > 11 ? 5 : 9, all = (g_dock.n - 1) * (DOCK + gap) + DOCK_BIG;
    return (UI_W - all) / 2 + i * (DOCK + gap) + (i == at ? DOCK_BIG / 2 : i > at ? DOCK_BIG - DOCK + DOCK / 2 : DOCK / 2);
}
static bool has_dock(const UiView *v) { return g->window && v->n && (v->main || v->icon); }

// ---- sliders ---------------------------------------------------------------------------------------------------------------------
enum { SLIDER = 126, SLIDER_VALUE = 62 };        // how wide: it, and the number behind it
static int slider_x(int right) { return right - SLIDER_VALUE - SLIDER; }
static int steps_of(const UiView *v, int row) { return v->row[row].steps ? v->row[row].steps : UI_STEPS; }
static void slider(int x, int y, int step, int steps, bool on) {             // y: its middle
    const int at = x + step * SLIDER / steps;
    box(x - 3, y - 6, SLIDER + 6, 12, 6, INK, INK);
    box(x - 1, y - 4, SLIDER + 2, 8, 4, g->trough, g->trough);
    if (at > x + 4) box(x - 1, y - 4, at - x, 8, 4, g->pick_top, on ? WHITE : g->pick_end);
    box(at - 9, y - 11, 18, 22, 7, INK, INK);
    box(at - 6, y - 8, 12, 16, 5, WHITE, RGB(214, 224, 236));
}

// ---- the list ----------------------------------------------------------------------------------------------------------------
static void list(const UiView *v) {
    Area s = g->screen;
    if (v->preview) {                            // the list makes room for it
        s.w -= UI_PREVIEW_W + 16;
        const int x = s.x + s.w + 4, y = s.y + g->head + 8;
        box(x - 3, y - 3, UI_PREVIEW_W + 6, UI_PREVIEW_H + 6, 6, INK, INK);
        draw_picture(&g_to, &(Sprite){ v->preview, UI_PREVIEW_W, UI_PREVIEW_H }, x, y);
    }
    const int first = first_shown(v), h = row_h(), bar = v->n > g->shown ? 12 : 0;
    int y = s.y + g->head;
    bool signs = g->tile && (v->row[0].icon || (g_tiles && v->row[0].game_icon));
    for (int k = first; k < v->n && k < first + g->shown; k++) if (v->row[k - v->from].picture) signs = true;                  // (faces: in all looks)
    const int sign_w = g->tile ? tile_w() : UI_TILE_W;
    for (int k = first; k < v->n && k < first + g->shown; k++, y += h) {
        const int i = k - v->from;
        const bool on = k == v->at;
        if (g->window && k % 2) box(s.x, y, s.w, h, 0, g->stripe, g->stripe);
        if (on) box(s.x + g->pick_in, y, s.w - 2 * g->pick_in - bar, h, g->pick_r, g->pick_top, g->pick_end);
        else if (!g->window) box(s.x + 12, y + h - 1, s.w - 24 - bar, 1, 0, g->line, g->line);
        if (on && g->window) { box(s.x, y, s.w - bar, 3, 0, INK, INK); box(s.x, y + h - 3, s.w - bar, 3, 0, INK, INK); }
        const int right = s.x + s.w - bar - 30, left = s.x + 16 + (signs ? sign_w + 8 : 0), most = s.w - 130 - (left - s.x - 16);
        int wide = draw_width(SMALL_TEXT, v->row[i].value);
        if (wide > most) wide = most;
        const int rest = right - 12 - left - draw_width(BIG_TEXT, v->row[i].text) - 6;                   // (the panel beside a window shows it whole)
        if (g->window && wide > rest) wide = rest < 60 ? 0 : rest;
        const uint32_t *own = signs && v->row[i].picture ? v->row[i].picture : signs ? tile_of(v->row[i].game_icon ? v->row[i].game_icon : v->row[i].icon) : NULL;
        if (own) draw_picture(&g_to, &(Sprite){ own, UI_TILE_W, UI_TILE_H }, s.x + 12, y + (h - UI_TILE_H) / 2);
        else if (signs && g->tile) sign("tile", v->row[i].icon, s.x + 14 + tile_w() / 2, y + h / 2);
        if (v->row[i].slider) { slider(slider_x(right), y + h / 2, v->row[i].slider - 1, steps_of(v, i), on); wide = SLIDER_VALUE; text(SMALL_TEXT, right - draw_width(SMALL_TEXT, v->row[i].value), y, h, v->row[i].value, on ? (g->window ? INK : WHITE) : g->soft, wide); wide += SLIDER + 6; }
        else if (wide) text(SMALL_TEXT, right - wide, y, h, v->row[i].value, on ? (g->window ? INK : WHITE) : g->soft, wide);
        if (on && g->window) outlined(BIG_TEXT, left, y, h, v->row[i].text, right - wide - 12 - left);
        else text(BIG_TEXT, left, y, h, v->row[i].text, on ? WHITE : g->ink, right - wide - 12 - left);
        text(BIG_TEXT, right + 10 - g->pick_in, y, h, ">", on ? WHITE : g->line, 40);
    }
    if (bar) {                                   // where in the list this is
        const int all = h * g->shown - 8, part = all * g->shown / v->n < 14 ? 14 : all * g->shown / v->n;
        box(s.x + s.w - 10, s.y + g->head + 4, 6, all, 3, g->line, g->line);
        box(s.x + s.w - 10, s.y + g->head + 4 + (all - part) * first / (v->n - g->shown), 6, part, 3, g->pick_end, g->pick_end);
    }
}

// ---- covers to flip through ------------------------------------------------------------------------------------------------------
static float around(float d, int n) { while (d > (float)n / 2) d -= (float)n; while (d < -(float)n / 2) d += (float)n; return d; }   // (after the last comes the first)
static void covers(const UiView *v) {
    const Area s = g->screen;
    float way = around((float)v->at - g_flow, v->n);
    static int rows;
    if (rows != v->n) { rows = v->n; way = 0; }
    const float step = way > 1 || way < -1 ? way / 3 : way > 0 ? 0.25f : -0.25f;
    g_flows = way > 0.26f || way < -0.26f;
    g_flow = around(g_flows ? g_flow + step : (float)v->at, 2 * v->n);
    const Sprite all = draw_sprite("cover");
    const int middle_x = s.x + s.w / 2, y = s.y + 156, end = s.y + 266;
    for (int far = 3; far >= 0; far--) for (int i = 0; i < v->n; i++) {       // from the back to the front
        const float d = around((float)i - g_flow, v->n), a = d < 0 ? -d : d, side = a > 1 ? 1 : a;
        if ((int)(a + 0.5f) != far || !all.pixels) continue;
        const int w = (int)(172 - 96 * side), x = middle_x + (int)((d < 0 ? -1 : 1) * (150 * side + (a > 1 ? (a - 1) * 90 : 0))) - w / 2;
        const float near = 86 - 14 * side, off = 86 - 30 * side, left = d < 0 ? near : off, right = d < 0 ? off : near;
        const Sprite one = { all.pixels + (v->row[i].icon - 1) * all.w * all.h, all.w, all.h };
        draw_tilted(&g_to, &one, x, y, w, left, right, s.x, s.x + s.w, end, true);
        draw_tilted(&g_to, &one, x, y, w, left, right, s.x, s.x + s.w, end, false);
    }
    middle(BIG_TEXT, (Area){ s.x, s.y + 270, s.w, 34 }, v->row[v->at - v->from].text, WHITE, s.w - 40);
    middle(SMALL_TEXT, (Area){ s.x, s.y + 302, s.w, 24 }, v->row[v->at - v->from].value, g->soft, s.w - 40);
}

// ---- something that takes time -------------------------------------------------------------------------------------------------------
static void work(const UiView *v) {
    const Area s = screen_of(v);
    const int y = s.y + g->head + 14;
    for (int i = 0; i < 9; i++) {                // little bars that jump, as for music
        unsigned t = v->moment * (3 + (unsigned)i % 4) + (unsigned)(i * 37), h = t % 64;
        int tall = 8 + (int)(h < 32 ? h : 63 - h);
        box(s.x + s.w / 2 - 63 + i * 14, y + 42 - tall, 10, tall, 2, g->pick_top, g->pick_end);
    }
    if (v->name) middle(BIG_TEXT, (Area){ s.x, y + 48, s.w, 40 }, v->name, g->ink, s.w - 40);
    float done = v->done < 0 ? 0 : v->done > 1 ? 1 : v->done;
    int full = s.w - 68, at = (int)((float)full * done);
    box(s.x + 30, y + 94, full + 8, 26, 13, INK, INK);
    box(s.x + 33, y + 97, full + 2, 20, 10, g->trough, g->trough);
    if (at < 20) at = 20;
    box(s.x + 33, y + 97, at + 2, 20, 10, g->pick_top, g->pick_end);
    if (v->below) middle(SMALL_TEXT, (Area){ s.x, y + 126, s.w, 26 }, v->below, g->soft, s.w - 24);
    if (v->hint) middle(SMALL_TEXT, (Area){ s.x, y + 172, s.w, 36 }, v->hint, g->ink, s.w - 16);
}

// ---- the window: what is picked, large, and the dock ----------------------------------------------------------------------------------
static const Area CHOOSE = { 586, 326, 200, 38 };
static void window(const UiView *v) {
    const Area a = { 566, 0, 240, 0 };
    if (v->n) {
        sign("large", icon_of(v), a.x + a.w / 2, 174);
        const char *name = v->row[v->at - v->from].text;
        int w = draw_width(BIG_TEXT, name);
        if (w > a.w - 8) w = a.w - 8;
        outlined(BIG_TEXT, a.x + (a.w - w) / 2, 256, 34, name, w);
        middle(SMALL_TEXT, (Area){ a.x, 292, a.w, 24 }, v->row[v->at - v->from].value, INK, a.w);
        box(CHOOSE.x, CHOOSE.y, CHOOSE.w, CHOOSE.h, 19, INK, INK);
        box(CHOOSE.x + 3, CHOOSE.y + 3, CHOOSE.w - 6, CHOOSE.h - 6, 16, RGB(140, 206, 255), RGB(80, 168, 246));
        middle(SMALL_TEXT, CHOOSE, UI_CROSS "  Choose", INK, CHOOSE.w);
    }
    if (!has_dock(v)) return;
    const Sprite tray = draw_sprite("tray");
    draw_picture(&g_to, &tray, 140, 490);
    learn_dock(v);
    const int at = dock_of(icon_in_dock(v));
    for (int i = 0; i < g_dock.n; i++) if (i != at) sign("dock", g_dock.icon[i], dock_x(i, at), DOCK_FOOT - DOCK / 2);
    if (at >= 0) sign("dockbig", g_dock.icon[at], dock_x(at, at), DOCK_FOOT - DOCK_BIG / 2 - 5);
}

static void draw_on(uint32_t *picture, int height, const UiView *v, int lower) {
    Sprite player = draw_sprite("back");
    if (!player.pixels) player = draw_sprite("player");
    g_flows = false;
    if (!player.pixels || lower >= UI_H) return;
    g_to = (Canvas){ picture, UI_W, UI_W, height, lower };
    if (v->card) { card_draw(&g_to, v); return; }
    draw_picture(&g_to, &player, g->x, g->y);
    const Sprite cable = { player.pixels, player.w, 1 };
    if (!g->window) for (int y = -lower; y < 0; y++) draw_picture(&g_to, &cable, g->x, y);       // (above it there is more of the cable)
    const Area s = screen_of(v);
    const char *title = v->title ? v->title : "";
    const int corner = v->corner ? draw_width(SMALL_TEXT, v->corner) : 0;
    if (g->window) {
        text(BIG_TEXT, 44, 0, 30, "TSTO Vita", INK, 200);
        if (corner) text(SMALL_TEXT, UI_W - 14 - corner, 0, 30, v->corner, INK, corner);
        middle(BIG_TEXT, (Area){ 250, 50, 460, 40 }, title, INK, 460);
        box(s.x - 5, s.y - 5, s.w + 10, s.h + 10, g->radius + 5, INK, INK);
        box(s.x, s.y, s.w, s.h, g->radius, g->paper, g->paper);
    } else {
        if (g->paper) {
            box(s.x, s.y, s.w, s.h, g->radius, g->paper, g->paper);
            box(s.x, s.y, s.w, g->head, g->radius, g->head_top, g->head_end);
            box(s.x, s.y + g->head - g->radius, s.w, g->radius - 1, 0, g->head_end, g->head_end);
            box(s.x, s.y + g->head - 1, s.w, 1, 0, g->soft, g->soft);
        }
        if (corner) text(SMALL_TEXT, s.x + s.w - 14 - corner, s.y, g->head - 2, v->corner, g->ink, corner);
        if (corner) text(BIG_TEXT, s.x + 16, s.y, g->head - 2, title, g->ink, s.w - 40 - corner);
        else middle(BIG_TEXT, (Area){ s.x, s.y, s.w, g->head - 2 }, title, g->ink, s.w - 24);
    }
    if (is_flow(v)) covers(v); else if (v->n) list(v); else work(v);
    if (g->window) window(v);
    const Area f = g->foot;
    for (int i = 0; i < UI_KEYS; i++) {
        if (!v->key[i]) continue;
        const Area k = { key_x(i), f.y + 3, key_w(), f.h - 6 };
        box(k.x, k.y, k.w, k.h, 10, INK, INK);
        box(k.x + 1, k.y + 1, k.w - 2, k.h - 2, 9, RGB(250, 252, 254), RGB(190, 208, 224));
        middle(SMALL_TEXT, k, v->key[i], INK, k.w - 8);
    }
    if (v->hint && v->n) middle(SMALL_TEXT, f, v->hint, g->window ? INK : g->soft, f.w - 16);
}

void player_draw(uint32_t *picture, const uint32_t *back, const UiView *v, int lower) {
    memcpy(picture, back, UI_W * UI_H * 4);
    draw_on(picture, UI_H, v, lower);
}

static struct { uint16_t from, to; } g_drawn[UI_LAYER_H];     // the part of each row of the layer that isn't empty
static bool g_cable;                             // above the player there is more of its cable
// Drawn over black and over white: what is the same was covered, what differs by 255 is empty, and in between is how much of `back` shows through
void player_layer(uint32_t *layer, uint32_t *spare, const UiView *v) {
    memset(layer, 0, UI_W * UI_LAYER_H * 4);
    memset(spare, 0xff, UI_W * UI_LAYER_H * 4);
    draw_on(layer, UI_LAYER_H, v, 0);
    draw_on(spare, UI_LAYER_H, v, 0);
    g_cable = !g->window && !v->card;
    for (int y = 0; y < UI_LAYER_H; y++) {
        uint32_t *row = layer + y * UI_W;
        const uint32_t *white = spare + y * UI_W;
        int from = UI_W, to = 0;
        for (int x = 0; x < UI_W; x++) {
            int through = (int)(white[x] >> 8 & 0xff) - (int)(row[x] >> 8 & 0xff);
            through = through < 0 ? 0 : through > 255 ? 255 : through;
            const uint32_t a = 255u - (uint32_t)through;
            row[x] = a << 24 | (a ? row[x] & 0xffffff : 0);
            if (a) { if (x < from) from = x; to = x + 1; }
        }
        g_drawn[y].from = (uint16_t)(from < to ? from : 0);
        g_drawn[y].to = (uint16_t)to;
    }
}
void player_slide(uint32_t *out, const uint32_t *back, const uint32_t *layer, int lower) {
    for (int y = 0; y < UI_H; y++, out += UI_W, back += UI_W) {
        int k = y - lower;
        if (k < 0 && g_cable) k = 0;
        if (lower >= UI_H || k < 0 || k >= UI_LAYER_H || !g_drawn[k].to) { memcpy(out, back, UI_W * 4); continue; }
        const uint32_t *top = layer + k * UI_W;
        const int from = g_drawn[k].from, to = g_drawn[k].to;
        memcpy(out, back, (size_t)from * 4);
        for (int x = from; x < to; x++) {
            const uint32_t c = top[x], a = c >> 24;
            if (a == 255) { out[x] = c; continue; }
            const uint32_t under = back[x];
            if (!a) { out[x] = under; continue; }
            const uint32_t keep = 256 - a, rb = ((under & 0xff00ff) * keep >> 8) & 0xff00ff, gr = ((under >> 8 & 0xff) * keep >> 8) & 0xff;
            out[x] = 0xff000000u | ((c & 0xffffff) + rb + (gr << 8));
        }
        memcpy(out + to, back + to, (size_t)(UI_W - to) * 4);
    }
}

static bool is_in(Area a, int x, int y) { return x >= a.x && y >= a.y && x < a.x + a.w && y < a.y + a.h; }
int player_touched(const UiView *v, int x, int y) {
    if (v->card) return card_touched(v, x, y);
    const int kx = x - g->knob_x, ky = y - g->knob_y, r = g->knob_r;
    if (r && kx * kx + ky * ky < (r + 12) * (r + 12)) {
        const int inner = r * 2 / 5;
        if (is_flow(v) && (kx < -inner || kx > inner) && kx * kx > ky * ky) return kx < 0 ? UI_UP : UI_DOWN;
        return ky < -inner ? UI_UP : ky > inner ? UI_DOWN : UI_OK;
    }
    if (has_dock(v) && v->main && y >= DOCK_FOOT - DOCK_BIG)
        for (int i = 0; i < v->n; i++) { const int d = x - dock_x(i, v->at); if (d >= -DOCK / 2 - 2 && d <= DOCK / 2 + 2) return i; }
    if (g->window && v->n && is_in(CHOOSE, x, y)) return UI_OK;
    if (is_in(g->foot, x, y)) {
        const int i = (x - g->foot.x - 6) / ((g->foot.w - 12) / UI_KEYS);
        return x >= g->foot.x + 6 && i < UI_KEYS && v->key[i] ? UI_KEY - i : UI_NOTHING;
    }
    const Area s = g->screen;
    if (!v->n || !is_in(s, x, y) || y < s.y + g->head) return UI_NOTHING;
    if (is_flow(v)) { const int d = x - s.x - s.w / 2; return d < -90 ? UI_UP : d > 90 ? UI_DOWN : UI_OK; }
    const int k = (y - s.y - g->head) / row_h(), row = first_shown(v) + k;
    if (k >= g->shown || row >= v->n) return UI_NOTHING;
    const int left = slider_x(s.x + s.w - (v->n > g->shown ? 12 : 0) - 30), steps = steps_of(v, row - v->from), way = x - left + SLIDER / steps / 2;
    if (!v->row[row - v->from].slider || x < left - 14 || x > left + SLIDER + 14) return row;
    const int step = way < 0 ? 0 : way * steps / SLIDER;
    return UI_SLIDER - UI_SLIDER_ROW * row - (step > steps ? steps : step);
}

void picture_fit(uint32_t *out, const uint32_t *in, int pitch, int w, int h) {
    if (w == UI_W && h == UI_H) {                // the usual one: as large as ours already, only copied (up to 0.5.0 each point was worked out)
        for (int y = 0; y < UI_H; y++) for (int x = 0; x < UI_W; x++) out[y * UI_W + x] = in[y * pitch + x] | 0xff000000u;
        return;
    }
    for (int y = 0; y < UI_H; y++) {
        unsigned fy = (unsigned)(y * (h - 1) * 256 / (UI_H - 1)), y0 = fy >> 8, ay = fy & 255;
        const uint32_t *a = in + y0 * (unsigned)pitch, *b = (int)y0 + 1 < h ? a + pitch : a;
        for (int x = 0; x < UI_W; x++) {
            unsigned fx = (unsigned)(x * (w - 1) * 256 / (UI_W - 1)), x0 = fx >> 8, ax = fx & 255, x1 = (int)x0 + 1 < w ? x0 + 1 : x0;
            out[y * UI_W + x] = draw_mix(draw_mix(a[x0], a[x1], ax), draw_mix(b[x0], b[x1], ax), ay);
        }
    }
}
