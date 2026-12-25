#pragma once
// The game with the Vita's buttons and sticks (pad.c).
#include "buttons.h"
#include "../loader/so_loader.h"

typedef struct { unsigned held; float left_x, left_y, right_x, right_y; } PadState;           // held: 1 << PadButton; sticks: -1 to 1, down is more

void pad_apply(const SoModule *scorpio, int width, int height);              // the size of the game's screen
void pad_frame(const PadState *now);             // before each frame, after the touch screen's samples (touch.h)
bool pad_touch(bool down, int x, int y);         // the only finger on the screen: true when it is on something of ours ("collect"), so it isn't for the game
void pad_rest(void);                             // the screen was touched, or a menu of ours opens: the pointer goes away

// What is to be drawn over the picture, on the game's screen
typedef struct { PadButton button; const char *text; } PadTip;
typedef struct {
    enum { VIEW_NOTHING, VIEW_POINTER, VIEW_FRAME } what;                    // a frame around the button that is picked
    int x, y, w, h;
    PadTip tips[5];                              // what the buttons do at the moment
    int tip_count;
    // The cross at the lower left (hud.h): what is ours in it, "collect" and the D-pad in its middle, and which button does the same as a button of the game
    bool cross, collecting;
    int cross_x, cross_y, cross_size, cross_step;                            // of "collect"; the middle is one step further down
    struct { bool on; PadButton button; int x, y; } sign[8];                 // x, y: its middle
    float size;                                  // how large the game's buttons are, 1 to 1.7: the signs and the line in windows go by it
    bool in_window;                              // the tips are for one of the game's windows: a line at the bottom, whatever the setting says
    bool at_top;                                 // of the window: at the bottom is one of the game's buttons
    // The cross of the edit mode: what is ours in it is its middle, with the button to be held for it, or -1
    int edit_x, edit_y, edit_size;                                           // size 0: it isn't there
    PadButton edit_button;
    bool edit_held;
} PadView;
PadView pad_view(void);
