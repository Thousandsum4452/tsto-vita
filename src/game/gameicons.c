// Small pictures out of the user's own copy of the game, for what we draw among its buttons.
//
// The game has its icons in one sheet of 1024x1024 (package "menuatlas-iphone": scorpio_linear0.rgb, RGBA4444), and a list with the name and place of
// each (scorpio_linear.xml). Others are files of their own in the packages of the game's events. Nothing of it comes with the app: it is cut out here, on the user's console, from the user's files.
#include "gameicons.h"
#include "pictures.h"
#include "../gfx/gl_vita.h"
#include "../content/packages.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../setup/zip.h"
#include "../ui/player.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GameIcon g_money;
static uint32_t g_sheet;
GameIcon gameicon_money(void) { return g_money; }
uint32_t gameicons_sheet(void) { return g_sheet; }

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
        if (on_its_side) to->pixels[i * h + h - 1 - j] = color; else to->pixels[j * w + i] = color;
    }
    return true;
}

typedef struct { uint8_t *pixels; size_t size; char *list; } Sheet;
static bool open_sheet(Sheet *s) {
    char path[400];
    Zip z;
    *s = (Sheet){ 0 };
    if (!packages_find("/menuatlas-iphone-", path, sizeof path) || !zip_open(&z, path)) return false;
    size_t letters = 0;
    const ZipEntry *sheet_at = zip_find(&z, "scorpio_linear0.rgb"), *list_at = zip_find(&z, "scorpio_linear.xml");
    s->pixels = sheet_at ? zip_read(&z, sheet_at, &s->size) : NULL;
    char *list = list_at ? zip_read(&z, list_at, &letters) : NULL;
    s->list = list ? malloc(letters + 1) : NULL;
    zip_close(&z);
    if (s->list) { memcpy(s->list, list, letters); s->list[letters] = 0; }
    free(list);
    return s->pixels && s->list && s->size > 8;
}
static void close_sheet(Sheet *s) { free(s->pixels); free(s->list); *s = (Sheet){ 0 }; }

void gameicons_prepare(void) {
    const uint64_t t0 = plat_ms();
    if (g_money.pixels) return;
    Sheet s;
    const bool ok = open_sheet(&s) && cut(&g_money, "ICO_GAME_Money_03", s.list, s.pixels, s.size);
    if (ok) g_sheet = gl_picture_key(s.pixels + 8, s.size - 8);
    close_sheet(&s);
    if (ok) LOGI("icons", "the game's icons are read, in %u ms", (unsigned)(plat_ms() - t0));
    else LOGW("icons", "the game's icons aren't on the card, or not as expected");
}

// ---- the menu's signs ------------------------------------------------------------------------------------------------------------------
// package NULL: from the sheet. Which picture says what was chosen by looking at all 23,672 of the game's menus
typedef struct { uint8_t sign; const char *package, *name; } Source;
static const Source g_sources[] = {
    { UI_GO_ON, "/menu-iphone-", "indicator_jobcomplete" }, { UI_CHEATS, "/TragicMagicMenu-iphone-", "indicator_tragicmagic_currency" }, { UI_CONTROLS, "/GameOfGames2Menu-iphone-", "ico_mhud_gameofgames2_event" },
    { UI_VIDEO, "/Season33PrizeTrackMenu-iphone-", "ico_priz_season33_event_lg" }, { UI_LOOK, "/Pride2017Menu-iphone-", "indicator_pride2017_sidewalk" }, { UI_TOWN, "/Xmas2016_Takedown_Build_Menu-iphone-", "simpsonshouse_menu" },
    { UI_CLOSE, "/THoHXXXMenu-iphone-", "indicator_thohxxx_act1currency" }, { UI_DONUT, "/menu-iphone-", "specialprize_donuts" }, { UI_EVENT, "/IntoTheSimpsonsverseMenu-iphone-", "ico_stor_mysteryboxtoken" },
    { UI_PICTURE, "/TheGreatBurnsbyMenu-iphone-", "indicator_thegreatburnsby_currency" }, { UI_SPEED, "/Xmas2016_Takedown_Build_Menu-iphone-", "duffbeercar_menu" }, { UI_SIZE, "/NewYears2023Menu-iphone-", "ico_mhud_newyears2023_event" },
    { UI_FPS, NULL, "BSE_FMAP_odometer_frame" }, { UI_TOUCH, "/SpringfieldHeightsMenu-iphone-", "indicator_heights_smartdevice" }, { UI_TIPS, "/menu-iphone-", "indicator_question" },
    { UI_STICKS, "/RiseOfTheRobotsMenu-iphone-", "indicator_riseoftherobots_act2currency" }, { UI_MAP, "/NorthwardBoundMenu-iphone-", "indicator_northwardbound_prospectormaps" }, { UI_POINT, "/SimpsonsWrestlingMenu-iphone-", "indicator_simpsonswrestling_act3currency" },
    { UI_PICK, NULL, "ICO_MHUD_MoveButton" }, { UI_TAP, NULL, "ICO_GENR_CheckMark_LG" }, { UI_BACK, NULL, "ICO_FHUD_ArrowLG" }, { UI_BUILD, NULL, "ICO_MHUD_Build" }, { UI_MOVE, NULL, "ICO_BILD_Buildings" },
    { UI_TASKS, NULL, "ICO_MHUD_TasksClosed_LG" }, { UI_ZOOM_OUT, NULL, "BUT_GAME_RoadPlaceCancel" }, { UI_ZOOM_IN, NULL, "BUT_GAME_RoadPlaceAdd" }, { UI_TURN, NULL, "ICO_MOVE_Flip" },
    { UI_STORE, NULL, "ICO_MHUD_InventoryButton" }, { UI_USUAL, NULL, "ICO_GENR_MysteryDonut" } };
enum { SOURCES = sizeof g_sources / sizeof *g_sources };

static bool picture_of(GameIcon *to, const uint8_t *data, size_t size) {     // a file of its own: 8 bytes with its size at 4 and 6, then RGBA with 4 bits each, or 8
    const int w = data && size > 8 ? data[4] | data[5] << 8 : 0, h = data && size > 8 ? data[6] | data[7] << 8 : 0;
    const size_t points = (size_t)w * (size_t)h;
    const int bytes = !points || w > 512 || h > 512 ? 0 : size >= 8 + points * 4 ? 4 : size >= 8 + points * 2 ? 2 : 0;
    *to = (GameIcon){ bytes ? malloc(points * 4) : NULL, w, h };
    for (size_t i = 0; to->pixels && i < points; i++) {
        const uint8_t *p = data + 8 + i * (size_t)bytes;
        uint32_t c[4];
        if (bytes == 4) for (int k = 0; k < 4; k++) c[k] = p[k];
        else { const uint32_t v = p[0] | (uint32_t)p[1] << 8; for (int k = 0; k < 4; k++) c[k] = (v >> (12 - 4 * k) & 15) * 17; }
        to->pixels[i] = c[3] << 24 | c[2] * c[3] / 255 << 16 | c[1] * c[3] / 255 << 8 | c[0] * c[3] / 255;
    }
    return to->pixels != NULL;
}
static bool read_picture(GameIcon *to, const Zip *z, const char *name) {
    char file[80];
    size_t size = 0;
    snprintf(file, sizeof file, "%s.rgb", name);
    const ZipEntry *at = zip_find(z, file);
    uint8_t *data = at ? zip_read((Zip *)(uintptr_t)z, at, &size) : NULL;
    const bool ok = picture_of(to, data, size);
    free(data);
    return ok;
}
static uint32_t over(uint32_t below, uint32_t c) {
    uint32_t out = 0;
    for (int s = 0; s < 32; s += 8) { const uint32_t v = (c >> s & 255) + (below >> s & 255) * (255 - (c >> 24)) / 255; out |= (v > 255 ? 255 : v) << s; }
    return out;
}
// The frame counter: the game's own digits in their frame, as they are over a building whose job is running
static void put_digits(GameIcon *frame, const Sheet *s) {
    static const char *const digits[2] = { "ICO_FMAP_odometer_3", "ICO_FMAP_odometer_0" };
    for (int i = 0; i < 2; i++) {
        GameIcon d;
        if (!cut(&d, digits[i], s->list, s->pixels, s->size)) continue;
        const int left = frame->w / 2 - d.w - 1 + i * (d.w + 2), top = (frame->h - d.h) / 2;
        for (int y = 0; y < d.h; y++) for (int x = 0; x < d.w; x++)
            if (top + y >= 0 && top + y < frame->h && left + x >= 0 && left + x < frame->w) { uint32_t *p = &frame->pixels[(top + y) * frame->w + left + x]; *p = over(*p, d.pixels[y * d.w + x]); }
        free(d.pixels);
    }
}
// Into a tile: without its empty edges, as big as fits, and no more than a third bigger than it is
static void into_tile(uint32_t *tile, const GameIcon *p) {
    enum { FINE = 4 };                           // each point is the mean of 16
    int x0 = p->w, y0 = p->h, x1 = 0, y1 = 0;
    for (int y = 0; y < p->h; y++) for (int x = 0; x < p->w; x++) if (p->pixels[y * p->w + x] >> 24 > 8) { if (x < x0) x0 = x; if (x >= x1) x1 = x + 1; if (y < y0) y0 = y; if (y >= y1) y1 = y + 1; }
    if (x0 >= x1) return;
    const float w = (float)(x1 - x0), h = (float)(y1 - y0), size = fminf(1.3f, fminf((UI_TILE_W - 2) / w, (UI_TILE_H - 3) / h));
    const float left = (UI_TILE_W - w * size) / 2, top = (UI_TILE_H - h * size) / 2;
    for (int y = 0; y < UI_TILE_H; y++) for (int x = 0; x < UI_TILE_W; x++) {
        float sum[4] = { 0 };
        for (int k = 0; k < FINE * FINE; k++) {
            const float fx = ((float)x + ((float)(k % FINE) + 0.5f) / FINE - left) / size - 0.5f, fy = ((float)y + ((float)(k / FINE) + 0.5f) / FINE - top) / size - 0.5f;
            const int ix = (int)floorf(fx), iy = (int)floorf(fy);
            for (int c = 0; c < 4; c++) {
                const int px = x0 + ix + (c & 1), py = y0 + iy + (c >> 1);
                if (px < x0 || py < y0 || px >= x1 || py >= y1) continue;
                const float much = (c & 1 ? fx - (float)ix : 1 - fx + (float)ix) * (c >> 1 ? fy - (float)iy : 1 - fy + (float)iy);
                const uint32_t from = p->pixels[py * p->w + px];
                for (int s = 0; s < 4; s++) sum[s] += much * (float)(from >> 8 * s & 255);
            }
        }
        uint32_t c = 0;
        for (int s = 0; s < 4; s++) c |= (uint32_t)(sum[s] / (FINE * FINE) + 0.5f) << 8 * s;
        tile[y * UI_TILE_W + x] = c;
    }
}
bool gameicons_face(const char *name, uint32_t *tile) {
    uint32_t size = 0;
    GameIcon p;
    if (!name) return false;
    uint8_t *data = pictures_file(name, &size);
    const bool ok = picture_of(&p, data, size);
    if (ok) into_tile(tile, &p);
    if (ok) free(p.pixels);
    pictures_file_done(data);
    return ok;
}
// How much of the point `far` away belongs to this one, so that a picture made larger stays sharp (Catmull-Rom)
static float near_by(float far) {
    far = fabsf(far);
    return far < 1 ? (1.5f * far - 2.5f) * far * far + 1 : far < 2 ? ((-0.5f * far + 2.5f) * far - 4) * far + 2 : 0;
}
GameIcon gameicons_large(const char *name, int w, int h) {
    uint32_t bytes = 0;
    GameIcon p, to = { 0 };
    uint8_t *data = pictures_file(name, &bytes);
    const bool ok = picture_of(&p, data, bytes);
    pictures_file_done(data);
    if (!ok) return to;
    const float size = fminf((float)w / (float)p.w, (float)h / (float)p.h);
    to = (GameIcon){ NULL, (int)((float)p.w * size), (int)((float)p.h * size) };
    to.pixels = malloc((size_t)(to.w * to.h) * sizeof *to.pixels);
    for (int y = 0; to.pixels && y < to.h; y++) for (int x = 0; x < to.w; x++) {
        const float fx = ((float)x + 0.5f) / size - 0.5f, fy = ((float)y + 0.5f) / size - 0.5f;
        const int ix = (int)floorf(fx) - 1, iy = (int)floorf(fy) - 1;
        float sum[4] = { 0 };
        for (int j = iy; j < iy + 4; j++) for (int i = ix; i < ix + 4; i++) {
            if (i < 0 || j < 0 || i >= p.w || j >= p.h) continue;
            const float much = near_by(fx - (float)i) * near_by(fy - (float)j);
            for (int k = 0; k < 4; k++) sum[k] += much * (float)(p.pixels[j * p.w + i] >> 8 * k & 255);
        }
        const float solid = fminf(255, fmaxf(0, sum[3]));
        uint32_t c = (uint32_t)(solid + 0.5f) << 24;
        for (int k = 0; k < 3; k++) c |= (uint32_t)(fminf(solid, fmaxf(0, sum[k])) + 0.5f) << 8 * k;
        to.pixels[y * to.w + x] = c;
    }
    free(p.pixels);
    return to;
}
void gameicons_for_menu(const char *file, int packages) {
    enum { POINTS = UI_TILE_W * UI_TILE_H };
    _Static_assert(UI_GAME_ICONS - 1 <= (int)sizeof ((UiTiles *)0)->there, "room for all of them");
    uint32_t made_of = 2166136261u;              // changes with the list above
    for (int i = 0; i < SOURCES; i++) { for (const char *p = g_sources[i].name; *p; p++) made_of = (made_of ^ (uint8_t)*p) * 16777619u; made_of = (made_of ^ g_sources[i].sign) * 16777619u; }
    made_of = (made_of ^ (uint32_t)packages) * 16777619u;
    UiTiles t = { .magic = "" };
    FILE *f = fopen(file, "rb");
    const bool there = f && fread(&t, sizeof t, 1, f) == 1 && !memcmp(t.magic, UI_TILES_MAGIC, 8) && t.made_of == made_of && t.n == UI_GAME_ICONS - 1;
    if (f) fclose(f);
    if (there) return;

    const uint64_t t0 = plat_ms();
    uint32_t *tiles = calloc((UI_GAME_ICONS - 1) * POINTS, sizeof *tiles);
    if (!tiles) return;
    memset(&t, 0, sizeof t);
    memcpy(t.magic, UI_TILES_MAGIC, 8);
    t.made_of = made_of;
    t.n = UI_GAME_ICONS - 1;
    Sheet s;
    int n = 0;
    bool done[SOURCES] = { false };
    const bool sheet = open_sheet(&s);
    for (int i = 0; i < SOURCES; i++) {          // (all that come from one package at once: opening it takes the time)
        char path[400];
        Zip z;
        const char *package = g_sources[i].package;
        if (done[i] || (package && (!packages_find(package, path, sizeof path) || !zip_open(&z, path)))) continue;
        for (int k = i; k < SOURCES; k++) {
            const Source *from = &g_sources[k];
            if (package ? !from->package || strcmp(from->package, package) : from->package != NULL) continue;
            done[k] = true;
            GameIcon p;
            if (package ? !read_picture(&p, &z, from->name) : !sheet || !cut(&p, from->name, s.list, s.pixels, s.size)) continue;
            if (from->sign == UI_FPS) put_digits(&p, &s);
            into_tile(tiles + (from->sign - 1) * POINTS, &p);
            t.there[from->sign - 1] = 1;
            n++;
            free(p.pixels);
        }
        if (package) zip_close(&z);
    }
    close_sheet(&s);
    f = fopen(file, "wb");
    const bool ok = f && fwrite(&t, sizeof t, 1, f) == 1 && fwrite(tiles, sizeof *tiles, (UI_GAME_ICONS - 1) * POINTS, f) == (UI_GAME_ICONS - 1) * POINTS;
    if (f) fclose(f);
    if (!ok) remove(file);
    free(tiles);
    LOGI("icons", "%d of %d pictures for the menu found in the game%s, in %u ms", n, (int)SOURCES, ok ? "" : ", but they can't be written", (unsigned)(plat_ms() - t0));
}
