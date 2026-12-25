#pragma once
// Laying roads, pavements and water with the D-pad (laying.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void laying_apply(const SoModule *scorpio);
bool laying(void);                               // the game's tool for it is in use
// The square next to the piece in that direction, or, after presses that changed nothing, the one behind it: two corners of it on the ground.
// false: no piece has a place yet
typedef struct { float x, up, y; } LayingCorner;
bool laying_next(int dx, int dy, LayingCorner corner[2]);
bool laying_at(LayingCorner corner[2]);          // the piece itself
