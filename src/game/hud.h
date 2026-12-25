#pragma once
// The game's own buttons around the town, put where they are at hand for the D-pad (hud.c).
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stdint.h>

typedef enum { CELL_UP, CELL_RIGHT, CELL_DOWN, CELL_LEFT, CELLS } Cell;     // as PAD_UP and on
typedef struct { int x, y, w, h; } HudBox;       // on the game's screen

void hud_apply(const SoModule *scorpio, int width, int height);
// Before each frame. true: the game's buttons are on the screen, and in our places
bool hud_frame(void);
bool hud_edits(void);                            // those of the edit mode are: in the cross are roads, selecting, the inventory and putting everything away
bool hud_tasks_open(void);                       // the row of tasks at the left: the cross makes room for it
HudBox hud_box(Cell c);                          // where that part of the cross is
HudBox hud_middle(void);
uint32_t hud_button(Cell c);                     // the game's button there, as a number (spots.h); 0: there is none, or it is ours (up: collect)
bool hud_has(uint32_t button);                   // one of those here
uint32_t hud_button_of(int which);               // 0 move, 1 build: for the signs of the Vita's buttons on them; 0: not there
