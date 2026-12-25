#pragma once
// The marked squares while an area is selected or built on (squares.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void squares_apply(const SoModule *scorpio);
void squares_new_frame(void);                    // before each frame
bool squares_begin(const void *layer);           // a layer of the ground is about to be made anew (tiles.c). false: it would be the same
void squares_end(const void *layer);
