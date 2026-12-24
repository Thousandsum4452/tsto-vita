#pragma once
// What of the town is on the screen (view.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

typedef struct { float x, z, wide, high; } Stand;                            // the middle of the ground something stands on, how far it reaches from there, and up
// Can nothing of it be seen? Something close to the edge of the screen counts as seen
bool view_misses(const Stand *s);
bool view_moved(void);                           // since the frame before
void view_new_frame(void);
void view_apply(const SoModule *scorpio, int width, int height);
