// A plain text screen for setup and error messages, drawn straight into a framebuffer before the
// game's graphics (vitaGL) start. Closed again with screen_close() so vitaGL gets the display. Later, text over the game's
// own picture: a line near the bottom, the frame counter.
#include "screen.h"
#include "font.h"
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define W 960
#define H 544
#define FB_SIZE (2 * 1024 * 1024)                 // 960*544*4 rounded up to 256 KB blocks

static SceUID g_block = -1;
static uint32_t *g_fb;
static int g_line;

static const uint32_t BG = SCREEN_BG, FG = SCREEN_FG, ACCENT = SCREEN_ACCENT, ERR = 0xFF6B6BFF;

// Text on a background of a known colour, so the slow video memory is never read
static void put_char(const Picture *p, int x, int y, char ch, uint32_t color, uint32_t back) {
    if (ch < FONT_FIRST || ch >= FONT_FIRST + FONT_COUNT) ch = '?';
    const unsigned char *g = g_font[ch - FONT_FIRST];
    for (int r = 0; r < FONT_H && y + r < p->h; r++) {
        uint32_t *row = p->pixels + (y + r) * p->pitch;
        for (int c = 0; c < FONT_W && x + c < p->w; c++) {
            unsigned a = g[r * FONT_W + c];
            if (!a) continue;
            uint32_t out = 0xFF000000;
            for (int sh = 0; sh < 24; sh += 8) {
                unsigned fc = (color >> sh) & 255, bc = (back >> sh) & 255;
                out |= ((fc * a + bc * (255 - a)) / 255) << sh;
            }
            row[x + c] = out;
        }
    }
}

static void text_on(const Picture *p, int x, int y, const char *s, uint32_t color, uint32_t back) {
    for (; *s && x + FONT_W <= p->w; s++, x += FONT_W) put_char(p, x, y, *s, color, back);
}
static void box_on(const Picture *p, int x0, int y0, int w, int h, uint32_t color) {
    for (int y = y0 < 0 ? 0 : y0; y < y0 + h && y < p->h; y++)
        for (int x = x0 < 0 ? 0 : x0; x < x0 + w && x < p->w; x++) p->pixels[y * p->pitch + x] = color;
}
static void put_text(int x, int y, const char *s, uint32_t color) {
    const Picture own = { g_fb, W, W, H };
    text_on(&own, x, y, s, color, BG);
}

void screen_note(const Picture *p, const char *text) {
    int len = (int)strlen(text), max = (p->w - 40) / FONT_W;
    char cut[96];
    snprintf(cut, sizeof cut, "%.*s", len > max ? max : len, text);
    int w = (int)strlen(cut) * FONT_W + 32, x = (p->w - w) / 2, y = p->h - 58;
    box_on(p, x, y, w, FONT_H + 16, BG);
    text_on(p, x + 16, y + 8, cut, FG, BG);
}
void screen_corner(const Picture *p, const char *text) {
    int w = (int)strlen(text) * FONT_W + 12;
    box_on(p, p->w - w, 0, w, FONT_H + 4, BG);
    text_on(p, p->w - w + 6, 2, text, ACCENT, BG);
}

bool screen_open(void) {
    if (g_fb) return true;
    g_block = sceKernelAllocMemBlock("tsto_text_fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, FB_SIZE, NULL);
    if (g_block < 0) return false;
    sceKernelGetMemBlockBase(g_block, (void **)&g_fb);
    SceDisplayFrameBuf fb = { sizeof fb, g_fb, W, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, W, H };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    screen_clear("TSTO Vita");
    return true;
}

void screen_close(void) {
    if (!g_fb) return;
    sceDisplayWaitVblankStart();
    g_fb = NULL;
    sceKernelFreeMemBlock(g_block);
    g_block = -1;
}

void screen_clear(const char *title) {
    if (!g_fb) return;
    for (int i = 0; i < W * H; i++) g_fb[i] = BG;
    put_text(40, 30, title, ACCENT);
    for (int x = 40; x < W - 40; x++) g_fb[64 * W + x] = ACCENT;
    g_line = 0;
}

static void vline(uint32_t color, const char *fmt, va_list ap) {
    if (!g_fb) return;
    char buf[256];
    vsnprintf(buf, sizeof buf, fmt, ap);
    // wrap long lines at the screen edge
    const int max = (W - 80) / FONT_W;
    for (char *p = buf; *p;) {
        size_t n = strlen(p);
        char save = 0;
        if ((int)n > max) {
            int cut = max;
            while (cut > max / 2 && p[cut] != ' ') cut--;
            n = (size_t)cut;
            save = p[n];
            p[n] = 0;
        }
        if (g_line < 17) put_text(40, 84 + g_line * (FONT_H + 2), p, color);
        g_line++;
        if (!save) break;
        p[n] = save;
        p += n;
        while (*p == ' ') p++;
    }
}

void screen_line(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vline(FG, fmt, ap); va_end(ap); }
void screen_error(const char *fmt, ...) { va_list ap; va_start(ap, fmt); vline(ERR, fmt, ap); va_end(ap); }

void screen_progress(float f, const char *label) {
    if (!g_fb) return;
    int y = H - 90, x0 = 40, x1 = W - 40;
    for (int yy = y - 30; yy < y + 24; yy++)
        for (int x = x0; x < x1; x++) g_fb[yy * W + x] = BG;
    if (label) put_text(x0, y - 30, label, FG);
    int fill = x0 + (int)((float)(x1 - x0) * (f < 0 ? 0 : f > 1 ? 1 : f));
    for (int yy = y; yy < y + 16; yy++)
        for (int x = x0; x < x1; x++) g_fb[yy * W + x] = x < fill ? ACCENT : 0xFF3A2A22;
}

void screen_wait_button(const char *prompt) {
    screen_line(" ");
    screen_line("%s", prompt);
    SceCtrlData pad, last;
    memset(&last, 0xff, sizeof last);
    for (;;) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        if ((pad.buttons & SCE_CTRL_CROSS) && !(last.buttons & SCE_CTRL_CROSS)) break;
        last = pad;
        sceKernelDelayThread(16000);
    }
}
