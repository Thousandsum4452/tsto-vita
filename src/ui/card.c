// See card.h. Helper and large letters come from ui/card.bin; without it the card is there all the same.
#include "card.h"

typedef struct { int x, y, w, h; } Area;
static const Area CARD = { 58, 46, 844, 452 };
enum { LINE = 7, BUTTON_W = 262, BUTTON_H = 58, BUTTON_Y = 384, GAP = 22, LEFT = 316, FOOT_Y = 456, FEET_Y = 440 };
static const uint32_t INK = RGB(20, 18, 30), WHITE = RGB(255, 255, 255), PAPER = RGB(255, 250, 232), SOFT = RGB(92, 84, 78);

static Area button(int i) { return (Area){ LEFT + i * (BUTTON_W + GAP), BUTTON_Y, BUTTON_W, BUTTON_H }; }
static void middle(const Canvas *c, TextSize size, Area a, const char *s, uint32_t color) {
    int w = draw_width(size, s);
    if (w > a.w - 12) w = a.w - 12;
    draw_text(c, size, a.x + (a.w - w) / 2, a.y, a.h, s, color, w);
}
static void outlined(const Canvas *c, Area a, const char *s) {
    for (int i = 0; i < 9; i++) if (i != 4) middle(c, BIG_TEXT, (Area){ a.x + (i % 3 - 1) * 2, a.y + (i / 3 - 1) * 2, a.w, a.h }, s, INK);
    middle(c, BIG_TEXT, a, s, WHITE);
}
static void one_of(const Canvas *c, const char *name, int which, int x, int y) {
    Sprite s = draw_sprite(name);
    if (!s.pixels) return;
    s.pixels += which * s.w * s.h;
    draw_picture(c, &s, x, y);
}

void card_draw(const Canvas *c, const UiView *v) {
    const UiCard *k = v->card;
    const Area a = CARD;
    draw_box(c, a.x + 10, a.y + 12, a.w, a.h, 34, INK, INK);                 // its shadow, as in a comic: a second card behind it
    draw_box(c, a.x, a.y, a.w, a.h, 34, INK, INK);
    draw_box(c, a.x + LINE, a.y + LINE, a.w - 2 * LINE, a.h - 2 * LINE, 27, PAPER, PAPER);
    // At the left the sky, for the helper to stand in
    const int sky = LEFT - 26 - a.x - LINE;
    draw_box(c, a.x + LINE, a.y + LINE, sky, a.h - 2 * LINE, 27, k->glad ? RGB(120, 214, 130) : RGB(108, 190, 240), k->glad ? RGB(196, 240, 160) : RGB(190, 230, 250));
    for (int row = 0; row < 7; row++) for (int i = 0; i < 6; i++)             // (dots, as the colours of a comic are printed)
        if (24 + i * 38 + (row % 2) * 19 < sky - 44) draw_box(c, a.x + LINE + 24 + i * 38 + (row % 2) * 19, a.y + LINE + 20 + row * 24, 9 - row, 9 - row, (9 - row) / 2, WHITE, WHITE);
    draw_box(c, a.x + LINE + sky - 30, a.y + LINE, 30, a.h - 2 * LINE, 0, PAPER, PAPER);
    draw_box(c, a.x + LINE + sky - 30, a.y + LINE, 5, a.h - 2 * LINE, 0, INK, INK);
    if (k->who.pixels) draw_picture(c, &k->who, a.x + LINE + (sky - 30 - k->who.w) / 2, FEET_Y - k->who.h);
    else one_of(c, "helper", k->glad, a.x + 10, 118);
    one_of(c, "head", k->head, LEFT - 14, 58);

    int y = 150;
    for (int i = 0; i < CARD_BIG; i++) if (k->big[i]) { draw_text(c, BIG_TEXT, LEFT, y, 34, k->big[i], INK, a.x + a.w - LEFT - 24); y += 32; }
    y += 10;
    for (int i = 0; i < CARD_LINES; i++) {
        if (!k->line[i]) continue;
        draw_box(c, LEFT + 2, y + 7, 12, 12, 6, INK, INK);
        draw_box(c, LEFT + 5, y + 10, 6, 6, 3, RGB(255, 170, 40), RGB(255, 170, 40));
        draw_text(c, SMALL_TEXT, LEFT + 24, y, 26, k->line[i], INK, a.x + a.w - LEFT - 48);
        y += 27;
    }
    if (k->count) {
        const int w = draw_width(SMALL_TEXT, k->count) + 28;
        draw_box(c, LEFT, y + 6, w, 32, 16, INK, INK);
        draw_box(c, LEFT + 3, y + 9, w - 6, 26, 13, RGB(255, 226, 122), RGB(255, 206, 80));
        middle(c, SMALL_TEXT, (Area){ LEFT, y + 6, w, 32 }, k->count, INK);
    }
    for (int i = 0; i < v->n; i++) {
        const bool on = i == v->at;
        Area b = button(i);
        if (on) { b.x -= 4; b.y -= 4; b.w += 8; b.h += 8; }                   // (the one that is picked is larger, with a light around it)
        draw_box(c, b.x + 4, b.y + 6, b.w, b.h, 20, INK, INK);
        if (on) draw_box(c, b.x - 5, b.y - 5, b.w + 10, b.h + 10, 25, RGB(255, 176, 32), RGB(255, 140, 20));
        draw_box(c, b.x, b.y, b.w, b.h, 20, INK, INK);
        draw_box(c, b.x + 5, b.y + 5, b.w - 10, b.h - 10, 15, !i ? RGB(126, 222, 96) : RGB(214, 220, 230), !i ? RGB(56, 172, 62) : RGB(158, 168, 184));
        outlined(c, b, v->row[i].text);
    }
    if (k->foot) draw_text(c, SMALL_TEXT, LEFT, FOOT_Y, 28, k->foot, SOFT, a.x + a.w - LEFT - 20);
}

int card_touched(const UiView *v, int x, int y) {
    for (int i = 0; i < v->n; i++) {
        const Area b = button(i);
        if (x >= b.x - 8 && y >= b.y - 8 && x < b.x + b.w + 8 && y < b.y + b.h + 8) return i;
    }
    return UI_NOTHING;
}
