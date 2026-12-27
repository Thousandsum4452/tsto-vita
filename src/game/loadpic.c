// The loading screen of the game is a picture (splashscreen.rgb) with others over it: the family, a signature, the game's name in the user's language.
// With a loading picture of one's own, the first gets it in the part the Vita shows, and the others are made empty, as they are handed to the graphics.
// The game's files stay as they are. The town chooser and the START menu have the game's picture behind them, so they show it as well.
#include "loadpic.h"
#include "../gfx/gl_vita.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../setup/zip.h"
#include "../ui/pictures.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char g_path[500];

// Only the top left of the game's picture is one; the rest of it is empty. Of that the screen shows the whole height, and the middle of the width
// (measured: the game's own rules for a screen of 16:9, res-core's splashscreen.xml, come to the same)
static bool background(const void *was, void *to, int w, int h, bool four_bits) {
    const uint8_t *old = was;
    const int step = four_bits ? 2 : 4;
    int pw = 0, ph = 0;
    for (int y = 0; y < h; y++) for (int x = w - 1; x >= 0; x--) {
        const uint8_t *p = old + ((size_t)y * (size_t)w + (size_t)x) * (size_t)step;
        if (four_bits ? p[0] & 15 : p[3]) { if (x >= pw) pw = x + 1; ph = y + 1; break; }
    }
    if (pw < 16 || ph < 16) return false;
    int wide = (ph * 960 + 272) / 544;
    if (wide > pw) wide = pw;
    const int left = (pw - wide) / 2;
    uint32_t *picture = malloc((size_t)wide * (size_t)ph * 4);
    if (!picture || !pictures_fill(g_path, picture, wide, ph)) { free(picture); return false; }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {                 // (beyond the part its edge goes on: smoothing looks there)
        const int fx = x < left ? 0 : x - left >= wide ? wide - 1 : x - left, fy = y >= ph ? ph - 1 : y;
        const uint32_t c = picture[(size_t)fy * (size_t)wide + (size_t)fx];
        if (four_bits) ((uint16_t *)to)[(size_t)y * (size_t)w + (size_t)x] = (uint16_t)((c >> 4 & 15) << 12 | (c >> 12 & 15) << 8 | (c >> 20 & 15) << 4 | 15);
        else ((uint32_t *)to)[(size_t)y * (size_t)w + (size_t)x] = c;
    }
    free(picture);
    LOGI("pictures", "the loading screen has %s", strrchr(g_path, '/') + 1);
    return true;
}

void loadpic_prepare(void) {
    static PictureName names[PICTURES_MOST];
    pictures_list(names);                                                     // (so that the folder is there to put pictures into)
    if (!pictures_for_this_run(g_path, sizeof g_path)) return;
    char path[400];
    Zip z;
    snprintf(path, sizeof path, "%s/app/files/core/core-splashes-small/1", plat_data_dir());
    if (!zip_open(&z, path)) return;
    int n = 0;
    for (int i = 0; i < z.count; i++) {
        const char *name = z.entries[i].name;
        const bool first = !strcmp(name, "splashscreen.rgb");
        if (!first && strcmp(name, "splashfamily.rgb") && strcmp(name, "splashmattsig.rgb") && !(strncmp(name, "lang_", 5) == 0 && strstr(name, ".rgb"))) continue;
        size_t size = 0;
        uint8_t *d = zip_read(&z, &z.entries[i], &size);
        if (d && size > 8) {
            const int w = d[4] | d[5] << 8, h = d[6] | d[7] << 8;
            const size_t dots = (size_t)w * (size_t)h;
            if (dots && (size == 8 + dots * 4 || size == 8 + dots * 2)) { gl_replace(gl_picture_key(d + 8, size - 8), w, h, first ? background : NULL); n++; }
        }
        free(d);
    }
    zip_close(&z);
    if (!n) LOGW("pictures", "the game's loading pictures are not as expected: its own are shown");
}
