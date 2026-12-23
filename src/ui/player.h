#pragma once
// The menus' picture: a cartoon music player with a list on its screen (player.c). No Vita code in here, so that the bench can test
// it; the buttons, the touch screen and the display are in src/platform/vita/menu.c.
#include "draw.h"

enum { UI_W = 960, UI_H = 544 };                 // the picture it is drawn in: A8B8G8R8, UI_W pixels a row

enum { UI_ROWS = 40, UI_KEYS = 3 };
// The signs of the rows, in the order they are drawn in (tools/ui/make_looks.py). 0: none
enum { UI_NO_ICON, UI_GO_ON, UI_EVENT, UI_DONUT, UI_CONTROLS, UI_PICTURE, UI_SIZE, UI_TIPS, UI_FPS, UI_LOOK, UI_TOWN, UI_CLOSE, UI_TOUCH, UI_ICONS };
typedef struct {
    const char *title, *corner;                  // the line at the top; corner: at its right end, or NULL
    // A list ...
    struct { char text[40], value[40]; int icon, slider; } row[UI_ROWS];     // slider: 0, or 1 and the step it is at
    int n, at;                                   // rows, and the one that is picked
    int icon;                                    // what the page is about, when its rows have no signs
    const char *key[UI_KEYS];                    // below it: what else the buttons do; can be touched as well (NULL: none)
    const char *hint;                            // or a line of text there; with something that takes time: a line above them
    // ... or, with n == 0, something that takes time
    const char *name, *below;                    // what it is; a line below the bar
    float done;                                  // 0 to 1
    unsigned moment;                             // moves the little bars, so that it can be seen to be alive
} UiView;

// How the menus look. 0 is the player in ui.bin; the others have a file of their own in the same folder, which is read when it is chosen and is only
// in memory while a menu is open.
enum { UI_LOOKS = 4 };
void player_files(const char *folder);
bool player_look(int look);                      // false: it can't be read, and it is 0 now
const char *player_look_name(int look);
bool player_sideways(const UiView *v);           // left and right go from row to row
bool player_moves(void);                         // the last picture was one on the way to the next: draw again

// Draws the player over `back` (a whole picture as well), `lower` pixels below its place, or above it: for coming in and going
void player_draw(uint32_t *picture, const uint32_t *back, const UiView *v, int lower);
enum { UI_NOTHING = -1, UI_UP = -2, UI_DOWN = -3, UI_OK = -4, UI_KEY = -10, UI_SLIDER = -100, UI_STEPS = 9 };
// UI_KEY - i: key i. UI_SLIDER - 16 * row - step: that slider, there; it goes from step 0 to UI_STEPS
int player_touched(const UiView *v, int x, int y);       // what is there: a row, or one of these
void picture_fit(uint32_t *out, const uint32_t *in, int pitch, int w, int h);         // any picture, in the size of ours
