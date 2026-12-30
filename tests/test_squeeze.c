// Pictures in half the memory (src/gfx/squeeze.c): what comes out of the blocks is what went in, nearly, and lies where the chip looks for it
#include "../src/gfx/squeeze.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_good, g_bad;
#define CHECK(x) do { if (x) g_good++; else { g_bad++; printf("FAIL %d: %s\n", __LINE__, #x); } } while (0)
enum { SIDE = 512 };
static uint8_t g_page[SIDE * SIDE];

// (written after the format's description, not after squeeze.c)
static void dot(const uint8_t *page, unsigned x, unsigned y, int c[4]) {
    unsigned at = 0;
    for (int i = 0; i < 12; i++) at |= (y / 4 >> i & 1) << 2 * i | (x / 4 >> i & 1) << (2 * i + 1);
    const uint8_t *b = page + 16 * at;
    const unsigned i = y % 4 * 4 + x % 4;
    uint64_t which = 0;
    for (int k = 0; k < 6; k++) which |= (uint64_t)b[2 + k] << 8 * k;
    const int a = (int)(which >> 3 * i & 7), a0 = b[0], a1 = b[1];
    c[3] = a < 2 ? b[a] : a0 > a1 ? ((8 - a) * a0 + (a - 1) * a1) / 7 : a == 6 ? 0 : a == 7 ? 255 : ((6 - a) * a0 + (a - 1) * a1) / 5;
    const int e0 = b[8] | b[9] << 8, e1 = b[10] | b[11] << 8, k = b[12 + i / 4] >> i % 4 * 2 & 3, part = k == 0 ? 0 : k == 1 ? 6 : e0 <= e1 ? 3 : k == 2 ? 2 : 4;          // (in sixths)
    const int p[2][3] = { { (e0 >> 11) * 255 / 31, (e0 >> 5 & 63) * 255 / 63, (e0 & 31) * 255 / 31 }, { (e1 >> 11) * 255 / 31, (e1 >> 5 & 63) * 255 / 63, (e1 & 31) * 255 / 31 } };
    for (int s = 0; s < 3; s++) c[s] = e0 <= e1 && k == 3 ? 0 : (p[0][s] * (6 - part) + p[1][s] * part) / 6;                     // (the Vita's chip: black, as with DXT1)
}
// With the smaller end first the Vita takes the block for one of DXT1's with black in it: black dots all over the town, in 0.5.3 test 2
static int out_of_order(int x, int y, int w, int h) {
    int n = 0;
    for (int j = 0; j < h; j += 4) for (int i = 0; i < w; i += 4) {
        unsigned at = 0;
        for (int k = 0; k < 12; k++) at |= ((unsigned)(y + j) / 4 >> k & 1) << 2 * k | ((unsigned)(x + i) / 4 >> k & 1) << (2 * k + 1);
        const uint8_t *b = g_page + 16 * at;
        const int e0 = b[8] | b[9] << 8, e1 = b[10] | b[11] << 8;
        n += e0 < e1 || (e0 == e1 && (b[12] | b[13] | b[14] | b[15]));
    }
    return n;
}
typedef struct { int most, most_solid; } Off;
static Off off(int x, int y, const uint16_t *from, int w, int h) {
    Off o = { 0 };
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        const uint16_t d = from[j * w + i];
        int c[4], far = 0;
        dot(g_page, (unsigned)(x + i), (unsigned)(y + j), c);
        const int s = abs(c[3] - (d & 15) * 17);
        if (s > o.most_solid) o.most_solid = s;
        for (int k = 0; k < 3; k++) { const int e = abs(c[k] * c[3] / 255 - (d >> (12 - 4 * k) & 15) * 17); if (e > far) far = e; }          // (as the shader does it)
        if (far > o.most) o.most = far;
    }
    return o;
}
static void both(int x, int y, const uint16_t *from, int w, int h, int most, int most_quick) {
    static uint8_t blocks[256 * 256];
    squeeze(from, w, h, false, blocks);
    memset(g_page, 0xaa, sizeof g_page);
    squeezed_into(g_page, x, y, blocks, w, h);
    Off o = off(x, y, from, w, h);
    CHECK(!out_of_order(x, y, w, h));
    CHECK(o.most <= most && o.most_solid <= 21);
    if (o.most > most || o.most_solid > 21) printf("%dx%d: %d, solid %d\n", w, h, o.most, o.most_solid);
    int c[4], others = 0, empty = 1;             // beyond its edge there is nothing, and what is beside it was not touched
    for (int i = w; i < (w + 3) / 4 * 4; i++) for (int j = 0; j < h; j++) { dot(g_page, (unsigned)(x + i), (unsigned)(y + j), c); empty &= !c[3]; }
    for (int i = 0; i < SIDE * SIDE; i++) others += g_page[i] != 0xaa;
    CHECK(empty && others <= (int)squeezed_size(w, h));
    squeeze_into(g_page, x, y, from, w, h);
    o = off(x, y, from, w, h);
    CHECK(!out_of_order(x, y, w, h));
    CHECK(o.most <= most_quick && o.most_solid <= 21);
    if (o.most > most_quick) printf("%dx%d quickly: %d\n", w, h, o.most);
}
int main(void) {
    static uint16_t p[256 * 256];
    CHECK(squeezed_size(256, 256) == 65536 && squeezed_size(1, 5) == 32);
    for (int colour = 0; colour < 4096; colour += 37) {                      // one colour, solid or not
        for (int i = 0; i < 64; i++) { const int a = colour % 15 + 1, r = colour >> 8, g = colour >> 4 & 15, b = colour & 15; p[i] = (uint16_t)(r * a / 15 << 12 | g * a / 15 << 8 | b * a / 15 << 4 | a); }
        both(8, 4, p, 8, 8, 6, 6);
    }
    for (int i = 0; i < 4096; i++) p[i] = (uint16_t)((i * 7 + i / 64 * 3) % 5 < 2 ? 0x000f : 0xfc4f);         // a black line on yellow
    both(64, 128, p, 64, 64, 5, 5);
    for (int i = 0; i < 61 * 59; i++) p[i] = (uint16_t)(i % 7 < 2 ? 0 : i % 7 == 2 ? 0x1357 : 0x37bf);        // a soft edge, half solid, and nothing beside it; no whole blocks
    both(256, 0, p, 61, 59, 12, 12);
    for (int i = 0; i < 64 * 64; i++) p[i] = (uint16_t)(i % 4 == 0 ? 0x6b6f : i % 4 == 1 ? 0 : 0xa69f);         // two pieces with nothing between them: each keeps its colour
    both(0, 0, p, 64, 64, 6, 6);
    for (int i = 0; i < 100 * 100; i++) { const int v = (i % 100 + i / 100) / 14; p[i] = (uint16_t)(v << 12 | v << 8 | v << 4 | 15); }        // grey, darker and darker
    both(128, 256, p, 100, 100, 12, 12);
    unsigned seed = 5;                           // anything at all: it can't be right, but it stays in its place
    for (int i = 0; i < 256 * 256; i++) p[i] = (uint16_t)((seed = seed * 1103515245u + 12345u) >> 14 & 0xffff);
    for (int i = 0; i < 256 * 256; i++) if (i % 5 == 0 || !(p[i] & 15)) p[i] = 0;
    both(256, 256, p, 256, 256, 255, 255);
    printf("squeeze: %d good, %d bad\n", g_good, g_bad);
    return g_bad != 0;
}
