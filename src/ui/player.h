#pragma once
// The menus' picture: a cartoon music player with a list on its screen (player.c). No Vita code in here, so that the bench can test
// it; the buttons, the touch screen and the display are in src/platform/vita/menu.c.
#include "draw.h"

enum { UI_W = 960, UI_H = 544 };                 // the picture it is drawn in: A8B8G8R8, UI_W pixels a row

enum { UI_ROWS = 40, UI_KEYS = 3 };
// The signs of the rows, in the order they are drawn in (tools/ui/make_looks.py). 0: none
enum { UI_NO_ICON, UI_GO_ON, UI_EVENT, UI_DONUT, UI_CONTROLS, UI_PICTURE, UI_SIZE, UI_TIPS, UI_FPS, UI_LOOK, UI_TOWN, UI_CLOSE, UI_TOUCH, UI_CHEATS, UI_VIDEO, UI_ICONS };
// Some rows have a sign of their own only in the user's copy of the game (game/gameicons.c)
enum { UI_SPEED = UI_ICONS, UI_STICKS, UI_MAP, UI_POINT, UI_PICK, UI_TAP, UI_BACK, UI_BUILD, UI_MOVE, UI_TASKS, UI_ZOOM_OUT, UI_ZOOM_IN, UI_TURN, UI_STORE, UI_USUAL, UI_GAME_ICONS };
struct UiCard;
typedef struct {
    const struct UiCard *card;                   // a card is shown instead of the player: ui/card.h. NULL: none
    const char *title, *corner;                  // the line at the top; corner: at its right end, or NULL
    // A list ...
    struct { char text[64], value[40]; int icon, game_icon, slider, steps; const uint32_t *picture; } row[UI_ROWS];           // game_icon: instead of `icon`, when there are pictures of the game (0: the same);
                                                 // slider: 0, or 1 and the step it is at; steps: how many it has (0: UI_STEPS)
                                                 // picture: a tile of its own instead of a sign, or NULL
    int n, at;                                   // rows, and the one that is picked
    int from;                                    // a list can be longer than UI_ROWS: row[0] is this one of it (else 0), and those around the picked one are there
    int icon;                                    // what the page is about: one of the signs of the main page
    bool main;                                   // it is the main page
    const uint32_t *preview;                     // UI_PREVIEW_W x UI_PREVIEW_H, at the right of the list, or NULL
    const char *key[UI_KEYS];                    // below it: what else the buttons do; can be touched as well (NULL: none)
    const char *hint;                            // or a line of text there; with something that takes time: a line above them
    // ... or, with n == 0, something that takes time
    const char *name, *below;                    // what it is; a line below the bar
    float done;                                  // 0 to 1
    unsigned moment;                             // moves the little bars, so that it can be seen to be alive
} UiView;

// How the menus look. 0 is the player in ui.bin, with its signs in a file of their own; the others have all in one, in the same folder. That is read when the look
// is chosen and is only in memory while a menu is open.
enum { UI_LOOKS = 4 };
void player_files(const char *folder);
// The signs of look 0 can be pictures out of the user's own game: this file has them, made on his console. Without it, or where one is missing, the drawn ones are shown
enum { UI_PREVIEW_W = 176, UI_PREVIEW_H = 100 };      // a small picture beside a list
enum { UI_TILE_W = 56, UI_TILE_H = 46 };
typedef struct { char magic[8]; uint32_t made_of, n; uint8_t there[64]; } UiTiles;                    // then n pictures, UI_TILE_W by UI_TILE_H, premultiplied; the first one is sign 1
#define UI_TILES_MAGIC "TSTOic01"
void player_icons(const char *file);
bool player_look(int look);                      // false: it can't be read, and it is 0 now. -1: nothing in memory any more
const char *player_look_name(int look);
void player_card(bool there);                     // the pictures of a card: in memory only while one is shown
bool player_sideways(const UiView *v);           // left and right go from row to row
bool player_moves(void);                         // the last picture was one on the way to the next: draw again

// Draws the player over `back` (a whole picture as well), `lower` pixels below its place, or above it: for coming in and going
void player_draw(uint32_t *picture, const uint32_t *back, const UiView *v, int lower);
// For coming in and going the player is drawn once, by itself, into a layer, and that is then only laid over `back`, higher or lower: player_slide()
// shows what player_draw() would, but for a level or two of colour, in a fraction of the time. A layer is UI_W x UI_LAYER_H; `spare` is as large and only
// needed meanwhile. player_slide() writes `out` and never reads it, so that may be the screen's own memory
enum { UI_LAYER_H = UI_H + 32 };
void player_layer(uint32_t *layer, uint32_t *spare, const UiView *v);
void player_slide(uint32_t *out, const uint32_t *back, const uint32_t *layer, int lower);
enum { UI_NOTHING = -1, UI_UP = -2, UI_DOWN = -3, UI_OK = -4, UI_KEY = -10, UI_SLIDER = -100, UI_STEPS = 9, UI_SLIDER_ROW = 64 };
// UI_KEY - i: key i. UI_SLIDER - UI_SLIDER_ROW * row - step: that slider, there; it goes from step 0 to its last, which is below UI_SLIDER_ROW
int player_touched(const UiView *v, int x, int y);       // what is there: a row, or one of these
void picture_fit(uint32_t *out, const uint32_t *in, int pitch, int w, int h);         // any picture, in the size of ours
