#pragma once
// Laying roads, pavements and water with the D-pad (laying.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void laying_apply(const SoModule *scorpio);
bool laying(void);                               // the game's tool for it is in use
void laying_new_frame(void);
void laying_go(int dx, int dy);                  // one square on in that direction. Any number of them can be asked for in a frame: none is lost
void laying_put_down(void);                      // the first piece is being put down: what is asked for from now on is for the road that starts there
bool laying_draws(void);                         // that is done: a road is being drawn
typedef struct { float x, up, y; } LayingCorner;
bool laying_at(LayingCorner corner[2]);          // the piece, or the last one of the road: two corners of it on the ground
