#pragma once
// Drawing into a picture in memory: letters, the Vita's buttons, boxes and ready-made pictures, all from ui/ui.bin
// (tools/ui/make_ui.py makes it). No Vita code in here, so that the bench can test it.
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint32_t *pixels; int stride, w, h; int lower; } Canvas;   // A8B8G8R8; everything goes `lower` pixels further down
typedef struct { const uint32_t *pixels; int w, h; } Sprite;                // premultiplied

// The buttons, in texts
#define UI_SQUARE "\x81"
#define UI_TRIANGLE "\x82"
#define UI_CROSS "\x83"
#define UI_CIRCLE "\x84"
#define UI_DPAD "\x85"
#define UI_L "\x86"
#define UI_R "\x87"
#define UI_LEFT_STICK "\x88"
#define UI_RIGHT_STICK "\x89"
#define UI_SELECT "\x8a"
#define UI_START "\x8b"

typedef enum { SMALL_TEXT, BIG_TEXT } TextSize;

bool draw_load(const char *path);                // ui.bin
bool draw_look(const char *path);                // another file, with the pictures of a look; NULL: none any more
void draw_card(const char *path);                // a third one, with those of a card (card.h); NULL: none any more
void draw_unload(void);
Sprite draw_sprite(const char *name);            // pixels is NULL when there is none

int draw_width(TextSize size, const char *s);
// Text in a row of height h, not further than `room` pixels
void draw_text(const Canvas *c, TextSize size, int x, int y, int h, const char *s, uint32_t color, int room);
// A box from one colour at its top to another at its end, with corners of radius r
void draw_box(const Canvas *c, int x, int y, int w, int h, int r, uint32_t top, uint32_t end);
void draw_picture(const Canvas *c, const Sprite *s, int x, int y);
// Seen from the side: w wide, from `left` pixels above and below the middle at its left end to `right` at its right one. Nothing outside from..to, or from
// `end` on. below: what a shiny floor shows of it
void draw_tilted(const Canvas *c, const Sprite *s, int x, int middle, int w, float left, float right, int from, int to, int end, bool below);

#define RGB(r, g, b) (0xff000000u | (uint32_t)(b) << 16 | (uint32_t)(g) << 8 | (uint32_t)(r))
static inline uint32_t draw_mix(uint32_t to, uint32_t color, unsigned a) {   // a: 0 to 255
    uint32_t rb = to & 0xff00ff, g = to >> 8 & 0xff;
    a += a >> 7;
    rb = (rb + (((color & 0xff00ff) - rb) * a >> 8)) & 0xff00ff;
    g = (g + (((color >> 8 & 0xff) - g) * a >> 8)) & 0xff;
    return 0xff000000u | rb | g << 8;
}
