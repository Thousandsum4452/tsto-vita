#pragma once
// The town isn't drawn anew when only the map has moved (still.c).
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stdint.h>

void still_apply(const SoModule *scorpio);
void still_not(void);                            // something in the town has changed outside its turn: the next frame draws it anew
bool still_was_used(void);                       // this frame shows the town as an earlier one drew it
typedef struct { unsigned used, moved, changed, not_kept; const char *why; } StillCount;     // frames: used; drawn anew though the town had no turn, because the map had moved too far, something had changed, or the last one could not be kept
StillCount still_count(void);                    // since it was asked last
