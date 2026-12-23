// Small pictures out of the user's own copy of the game, for what we draw among its buttons.
//
// The game has its icons in one sheet of 1024x1024 (package "menuatlas-iphone": scorpio_linear0.rgb, RGBA4444), and a list with the name and place of
// each (scorpio_linear.xml). Nothing of it comes with the app: it is cut out here, on the user's console, from the user's files.
#include "gameicons.h"
#include "../content/packages.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../setup/zip.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GameIcon g_money;
GameIcon gameicon_money(void) { return g_money; }

static bool cut(GameIcon *to, const char *name, const char *list, const uint8_t *sheet, size_t size) {
    char at[80], turned[8] = "";
    int x, y, w, h;
    snprintf(at, sizeof at, "name=\"%s\"", name);
    const char *p = strstr(list, at);
    if (!p || !(p = strstr(p, " x=\"")) || sscanf(p, " x=\"%d\" y=\"%d\" w=\"%d\" h=\"%d\" rotated=\"%7[a-z]", &x, &y, &w, &h, turned) != 5) return false;
    const int sheet_w = sheet[4] | sheet[5] << 8, sheet_h = sheet[6] | sheet[7] << 8;
    if (x < 0 || y < 0 || w < 1 || h < 1 || w > 256 || h > 256 || x + w > sheet_w || y + h > sheet_h || size < 8 + (size_t)sheet_w * (size_t)sheet_h * 2) return false;
    const bool on_its_side = !strcmp(turned, "true");                        // (a quarter to the right)
    to->w = on_its_side ? h : w;
    to->h = on_its_side ? w : h;
    if (!(to->pixels = malloc((size_t)(w * h) * 4))) return false;
    for (int j = 0; j < h; j++) for (int i = 0; i < w; i++) {
        const uint8_t *from = sheet + 8 + 2 * ((size_t)(y + j) * (size_t)sheet_w + (size_t)(x + i));
        const uint32_t c = from[0] | (uint32_t)from[1] << 8, a = c & 15;
        const uint32_t color = (c >> 12) * a * 17 / 15 | (c >> 8 & 15) * a * 17 / 15 << 8 | (c >> 4 & 15) * a * 17 / 15 << 16 | a * 17 << 24;
        if (on_its_side) to->pixels[(w - 1 - i) * h + j] = color; else to->pixels[j * w + i] = color;
    }
    return true;
}

void gameicons_prepare(void) {
    char path[400];
    Zip z;
    const uint64_t t0 = plat_ms();
    if (g_money.pixels) return;
    if (!packages_find("/menuatlas-iphone-", path, sizeof path) || !zip_open(&z, path)) { LOGW("icons", "the game's icons aren't on the card"); return; }
    size_t size = 0, letters = 0;
    const ZipEntry *sheet_at = zip_find(&z, "scorpio_linear0.rgb"), *list_at = zip_find(&z, "scorpio_linear.xml");
    uint8_t *sheet = sheet_at ? zip_read(&z, sheet_at, &size) : NULL;
    char *list = list_at ? zip_read(&z, list_at, &letters) : NULL, *text = list ? malloc(letters + 1) : NULL;
    zip_close(&z);
    if (text) { memcpy(text, list, letters); text[letters] = 0; }
    const bool ok = sheet && text && size > 8 && cut(&g_money, "ICO_GAME_Money_03", text, sheet, size);
    free(sheet);
    free(list);
    free(text);
    if (ok) LOGI("icons", "the game's icons are read, in %u ms", (unsigned)(plat_ms() - t0));
    else LOGW("icons", "the game's icons are not as expected");
}
