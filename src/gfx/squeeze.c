// Pictures in half the memory: DXT5, which the Vita's graphics read as it is.
//
// A block of 4 x 4 dots gets two colours and two mixtures of them, and the same for how solid they are. That suits this game's art, flat colours with a black line around:
// nearly every block has one or two colours, and those are kept (nearly: 5 or 6 bits of the game's 4 bits a colour). Where three meet, one of them is only near.
//
// The game's pictures have their colours as dark as they are solid: a soft edge is a row of darker and darker dots, and what is empty has to be black, one colour more in every
// block at an edge. (Many pictures are pieces of a building side by side, put together again when it is drawn. With "empty" as a third colour between two pieces there was a line in the
// wrong colour down the wall.) So the colours are kept in full here, and the shader makes them as dark as they have to be (shaders.c). What is empty has no colour of its own
// then; it gets one of its neighbours', since the graphics mix the dots beside each other.
//
// Speed counts: a picture of 256 x 256 has 4096 blocks. So blocks of one colour, and empty ones, are done first and at once.
#include "squeeze.h"
#include <arm_neon.h>
#include <string.h>

typedef struct { int r, g, b; } Colour;
static int full(int c, int solid) { const int v = (c * 255 + solid / 2) / solid; return v > 255 ? 255 : v; }
static Colour colour(uint16_t d) {               // in full. (Not for empty ones)
    const int a = d & 15, r = d >> 12, g = d >> 8 & 15, b = d >> 4 & 15;
    return a == 15 ? (Colour){ r * 17, g * 17, b * 17 } : (Colour){ full(r, a), full(g, a), full(b, a) };
}
static uint16_t in_565(Colour c) { return (uint16_t)((c.r * 31 + 127) / 255 << 11 | (c.g * 63 + 127) / 255 << 5 | (c.b * 31 + 127) / 255); }
static Colour from_565(uint16_t v) { const int r = v >> 11, g = v >> 5 & 63, b = v & 31; return (Colour){ r << 3 | r >> 2, g << 2 | g >> 4, b << 3 | b >> 2 }; }
static int apart(Colour a, Colour b) { const int r = a.r - b.r, g = a.g - b.g, c = a.b - b.b; return 3 * r * r + 6 * g * g + c * c; }          // (as the eye sees it)

// Which of the four each dot gets. Returns how far off that is in all. n: different colours, each `many` times
static int choose(const Colour *c, const uint8_t *many, int n, uint16_t a, uint16_t b, uint8_t *which) {
    Colour p[4] = { from_565(a), from_565(b) };
    p[2] = (Colour){ (2 * p[0].r + p[1].r) / 3, (2 * p[0].g + p[1].g) / 3, (2 * p[0].b + p[1].b) / 3 };
    p[3] = (Colour){ (p[0].r + 2 * p[1].r) / 3, (p[0].g + 2 * p[1].g) / 3, (p[0].b + 2 * p[1].b) / 3 };
    int sum = 0;
    for (int i = 0; i < n; i++) {
        int best = apart(c[i], p[0]);
        which[i] = 0;
        for (int k = 1; k < 4; k++) { const int d = apart(c[i], p[k]); if (d < best) { best = d; which[i] = (uint8_t)k; } }
        sum += best * many[i];
    }
    return sum;
}
// The two ends that fit best to what each colour got (least squares)
static bool better_ends(const Colour *c, const uint8_t *many, int n, const uint8_t *which, uint16_t *a, uint16_t *b) {
    static const int part[4] = { 3, 0, 2, 1 };   // of the first end, in thirds
    int aa = 0, bb = 0, ab = 0;
    Colour x = { 0 }, y = { 0 };
    for (int i = 0; i < n; i++) {
        const int p = part[which[i]], q = 3 - p, m = many[i];
        aa += m * p * p; bb += m * q * q; ab += m * p * q;
        x.r += m * p * c[i].r; x.g += m * p * c[i].g; x.b += m * p * c[i].b;
        y.r += m * q * c[i].r; y.g += m * q * c[i].g; y.b += m * q * c[i].b;
    }
    const int det = aa * bb - ab * ab;
    if (!det) return false;
    const float f = 3.0f / (float)det;
#define END(u, v, w, k) ({ const float e = ((float)(u) * (float)x.k * (w) + (float)(v) * (float)y.k * (w)); (int)(e < 0 ? 0 : e > 255 ? 255 : e + 0.5f); })
    *a = in_565((Colour){ END(bb, -ab, f, r), END(bb, -ab, f, g), END(bb, -ab, f, b) });
    *b = in_565((Colour){ END(-ab, aa, f, r), END(-ab, aa, f, g), END(-ab, aa, f, b) });
#undef END
    return true;
}

static void solid(const uint16_t *d, uint8_t to[8]) {                          // how solid they are: 0 to 15
    int least = 15, most = 0;
    for (int i = 0; i < 16; i++) { const int a = d[i] & 15; if (a < least) least = a; if (a > most) most = a; }
    uint64_t bits = 0;
    if (least == most) { to[0] = to[1] = (uint8_t)(most * 17); memset(to + 2, 0, 6); return; }
    // Six in a row from the one end to the other, and nothing and all; or eight in a row
    int low = least, high = most;
    if (least == 0 || most == 15) {
        low = 15; high = 0;
        for (int i = 0; i < 16; i++) { const int a = d[i] & 15; if (a && a < 15) { if (a < low) low = a; if (a > high) high = a; } }
        if (low > high) low = high = 15;
        to[0] = (uint8_t)(low * 17); to[1] = (uint8_t)(high * 17);
        for (int i = 15; i >= 0; i--) {
            const int a = d[i] & 15;
            int k = a == 0 ? 6 : a == 15 ? 7 : high == low ? 0 : (5 * (a - low) + (high - low) / 2) / (high - low);
            if (k < 6) k = k == 0 ? 0 : k == 5 ? 1 : k + 1;
            bits = bits << 3 | (unsigned)k;
        }
    } else {
        to[0] = (uint8_t)(high * 17); to[1] = (uint8_t)(low * 17);
        for (int i = 15; i >= 0; i--) {
            int k = (7 * (high - (d[i] & 15)) + (high - low) / 2) / (high - low);
            k = k == 0 ? 0 : k == 7 ? 1 : k + 1;
            bits = bits << 3 | (unsigned)k;
        }
    }
    for (int i = 0; i < 6; i++) to[2 + i] = (uint8_t)(bits >> 8 * i);
}
static void choose_well(const Colour *c, const uint8_t *many, int n, uint16_t *a, uint16_t *b, uint8_t *which) {
    uint8_t other[16];
    int p = 0, q = 1, far = -1;                  // the two that are farthest apart
    for (int i = 0; i < n; i++) for (int k = i + 1; k < n; k++) { const int e = apart(c[i], c[k]) * (many[i] < many[k] ? many[i] : many[k]); if (e > far) { far = e; p = i; q = k; } }
    *a = in_565(c[p]);
    *b = in_565(c[q]);
    int off = choose(c, many, n, *a, *b, which);
    for (int round = 0; n > 2 && off && round < 3; round++) {
        uint16_t a2, b2;
        if (!better_ends(c, many, n, which, &a2, &b2)) break;
        const int off2 = choose(c, many, n, a2, b2, other);
        if (off2 >= off) break;
        off = off2;
        *a = a2;
        *b = b2;
        memcpy(which, other, (size_t)n);
    }
}

// The dots of a block with those around it, 6 x 6. For an empty one beside a dot that isn't: that dot
enum { AROUND = 6 };
static uint16_t neighbour(const uint16_t *d) {
    static const int8_t to[8] = { -1, 1, -AROUND, AROUND, -AROUND - 1, -AROUND + 1, AROUND - 1, AROUND + 1 };
    for (int i = 0; i < 8; i++) if (d[to[i]] & 15) return d[to[i]];
    return 0;
}
static void colours(const uint16_t *d, uint8_t to[8]) {                       // d: the first dot of the block in those
    Colour c[16];
    uint16_t seen[16];
    uint8_t many[16], which[16], of[16];         // many: how much it counts, a solid dot 8
    int n = 0;
    for (int i = 0; i < 16; i++) {
        const uint16_t *at = d + i / 4 * AROUND + i % 4;
        const bool empty = !(*at & 15);
        const uint16_t v = empty ? neighbour(at) : *at;
        of[i] = 255;
        if (!v) continue;                        // (nobody sees it)
        int k = 0;
        while (k < n && seen[k] != v) k++;
        if (k == n) { seen[n] = v; c[n] = colour(v); many[n++] = 0; }
        many[k] = (uint8_t)(many[k] + (empty ? 1 : ((v & 15) + 1) / 2));
        of[i] = (uint8_t)k;
    }
    uint16_t a = 0, b = 0;
    uint32_t bits = 0;
    if (n == 1) a = b = in_565(c[0]);
    else if (n > 1) {
        choose_well(c, many, n, &a, &b, which);
        for (int i = 15; i >= 0; i--) bits = bits << 2 | (of[i] == 255 ? 0u : which[of[i]]);
    }
    to[0] = (uint8_t)a; to[1] = (uint8_t)(a >> 8); to[2] = (uint8_t)b; to[3] = (uint8_t)(b >> 8);
    for (int i = 0; i < 4; i++) to[4 + i] = (uint8_t)(bits >> 8 * i);
}
// The same in a tenth of the time, all sixteen at once: the two ends are the darkest and the lightest, and each dot gets the nearest of the four along the line between them
static void colours_quickly(const uint16_t d[16], uint8_t to[8]) {
    static const uint8_t in_full[16] = { 0, 255, 127, 85, 63, 51, 42, 36, 31, 28, 25, 23, 21, 19, 18, 17 };        // 255 / how solid
    const uint8x16x2_t two = vld2q_u8((const uint8_t *)d);                    // low bytes (blue, solid) and high ones (red, green)
    const uint8x16_t low = vdupq_n_u8(15), solid = vandq_u8(two.val[0], low);
    const uint8x8x2_t table = { { vld1_u8(in_full), vld1_u8(in_full + 8) } };
    const uint8x16_t times = vcombine_u8(vtbl2_u8(table, vget_low_u8(solid)), vtbl2_u8(table, vget_high_u8(solid)));
    const uint8x16_t c[3] = { vmulq_u8(vminq_u8(vshrq_n_u8(two.val[1], 4), solid), times), vmulq_u8(vminq_u8(vandq_u8(two.val[1], low), solid), times),
                              vmulq_u8(vminq_u8(vshrq_n_u8(two.val[0], 4), solid), times) };
    uint8_t r[16], g[16], b[16], step[16];
    vst1q_u8(r, c[0]); vst1q_u8(g, c[1]); vst1q_u8(b, c[2]);
    int p = -1, q = -1, least = 1 << 20, most = -1;
    for (int i = 0; i < 16; i++) {
        if (!(d[i] & 15)) continue;
        const int light = 3 * r[i] + 6 * g[i] + b[i];
        if (light < least) { least = light; p = i; }
        if (light > most) { most = light; q = i; }
    }
    if (p < 0) { memset(to, 0, 8); return; }
    const uint16_t ends[2] = { in_565((Colour){ r[p], g[p], b[p] }), in_565((Colour){ r[q], g[q], b[q] }) };
    const int16_t way[3] = { (int16_t)(r[q] - r[p]), (int16_t)(g[q] - g[p]), (int16_t)(b[q] - b[p]) };
    const uint8_t from[3] = { r[p], g[p], b[p] };
    const int all = way[0] * way[0] + way[1] * way[1] + way[2] * way[2];
    uint16x4_t steps[4];
    for (int part = 0; part < 4; part++) {
        int32x4_t along = vdupq_n_s32(0);
        for (int k = 0; k < 3; k++) {
            const int16x8_t off = vreinterpretq_s16_u16(vsubl_u8(part < 2 ? vget_low_u8(c[k]) : vget_high_u8(c[k]), vdup_n_u8(from[k])));
            along = vmlal_n_s16(along, part & 1 ? vget_high_s16(off) : vget_low_s16(off), way[k]);
        }
        along = vmulq_n_s32(along, 6);
        const uint32x4_t n = vaddq_u32(vaddq_u32(vcgeq_s32(along, vdupq_n_s32(all)), vcgeq_s32(along, vdupq_n_s32(3 * all))), vcgeq_s32(along, vdupq_n_s32(5 * all)));
        steps[part] = vmovn_u32(vreinterpretq_u32_s32(vnegq_s32(vreinterpretq_s32_u32(n))));         // 0 to 3 from the one end to the other
    }
    vst1q_u8(step, vcombine_u8(vmovn_u16(vcombine_u16(steps[0], steps[1])), vmovn_u16(vcombine_u16(steps[2], steps[3]))));
    uint32_t bits = 0;
    for (int i = 15; i >= 0; i--) bits = bits << 2 | (0x78u >> 2 * step[i] & 3);                      // (0, 2, 3, 1)
    memcpy(to, ends, 4);
    memcpy(to + 4, &bits, 4);
}
static void block_at(const uint16_t *from, int w, int h, int left, int top, bool quick, uint8_t to[16]) {
    const bool whole = left + 4 <= w && top + 4 <= h;
    if (whole) {                                 // one colour, as most are
        const uint16_t *at = from + top * w + left;
        const uint64_t first = at[0] * 0x0001000100010001ull;
        uint64_t row, others = 0;
        for (int y = 0; y < 4; y++) { memcpy(&row, at + y * w, 8); others |= row ^ first; }
        if (!others && at[0] & 15) {
            const uint16_t v = in_565(colour(at[0]));
            memset(to, 0, 16);
            to[0] = to[1] = (uint8_t)((at[0] & 15) * 17);
            to[8] = to[10] = (uint8_t)v;
            to[9] = to[11] = (uint8_t)(v >> 8);
            return;
        }
    }
    uint16_t d[AROUND * AROUND] = { 0 }, inner[16];
    if (quick) {
        if (whole) for (int y = 0; y < 4; y++) memcpy(inner + 4 * y, from + (top + y) * w + left, 8);
        else for (int i = 0; i < 16; i++) inner[i] = left + i % 4 < w && top + i / 4 < h ? from[(top + i / 4) * w + left + i % 4] : 0;
        solid(inner, to);
        colours_quickly(inner, to + 8);
        return;
    }
    if (left > 0 && top > 0 && left + 5 <= w && top + 5 <= h) for (int y = 0; y < AROUND; y++) memcpy(d + y * AROUND, from + (top - 1 + y) * w + left - 1, AROUND * 2);
    else for (int y = 0; y < AROUND; y++) for (int x = 0; x < AROUND; x++) {
        const int px = left - 1 + x, py = top - 1 + y;
        if (px >= 0 && py >= 0 && px < w && py < h) d[y * AROUND + x] = from[py * w + px];
    }
    for (int y = 0; y < 4; y++) memcpy(inner + 4 * y, d + (y + 1) * AROUND + 1, 8);
    solid(inner, to);
    colours(d + AROUND + 1, to + 8);
}
void squeeze(const uint16_t *from, int w, int h, bool quick, uint8_t *to) {
    for (int y = 0; y < h; y += 4) for (int x = 0; x < w; x += 4, to += 16) block_at(from, w, h, x, y, quick, to);
}
// The end with the greater number has to be the first. On paper DXT5 has four colours either way, but the Vita reads it as DXT1: the other way round there are three, and the
// fourth is black (0.5.3 test 2 had black dots in every roof). Done where a block goes to the graphics, so what lies in the album from then is right as well.
static uint8x16_t in_order(uint8x16_t block) {
    const uint32_t ends = vgetq_lane_u32(vreinterpretq_u32_u8(block), 2), first = ends & 0xffff, second = ends >> 16;
    if (first > second) return block;
    uint32x4_t b = vreinterpretq_u32_u8(block);
    b = vsetq_lane_u32(second | first << 16, b, 2);
    b = vsetq_lane_u32(first == second ? 0 : vgetq_lane_u32(b, 3) ^ 0x55555555u, b, 3);         // (0 and 1 change places, and 2 and 3)
    return vreinterpretq_u8_u32(b);
}
// The bits of x and y take turns, y first: blocks that are near each other lie near each other
static uint32_t spread(uint32_t v) { v = (v | v << 8) & 0x00ff00ffu; v = (v | v << 4) & 0x0f0f0f0fu; v = (v | v << 2) & 0x33333333u; return (v | v << 1) & 0x55555555u; }
static uint32_t next(uint32_t spread_out, uint32_t bits) { return ((spread_out | ~bits) + 1) & bits; }                    // one more, without spreading it again
#define X_BITS 0xaaaaaaaau
#define Y_BITS 0x55555555u
void squeezed_into(uint8_t *page, int x, int y, const uint8_t *blocks, int w, int h) {
    const uint32_t first = spread((uint32_t)x / 4) << 1;
    uint32_t row = spread((uint32_t)y / 4);
    for (int top = 0; top < h; top += 4, row = next(row, Y_BITS)) {
        uint32_t at = first;
        for (int left = 0; left < w; left += 4, at = next(at, X_BITS), blocks += 16) vst1q_u8(page + 16 * (at | row), in_order(vld1q_u8(blocks)));
    }
}
void squeeze_into(uint8_t *page, int x, int y, const uint16_t *from, int w, int h) {
    const uint32_t first = spread((uint32_t)x / 4) << 1;
    uint32_t row = spread((uint32_t)y / 4);
    for (int top = 0; top < h; top += 4, row = next(row, Y_BITS)) {
        uint32_t at = first;
        for (int left = 0; left < w; left += 4, at = next(at, X_BITS)) {
            uint8_t block[16];
            block_at(from, w, h, left, top, true, block);
            vst1q_u8(page + 16 * (at | row), in_order(vld1q_u8(block)));
        }
    }
}
