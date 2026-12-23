#pragma once
// The values that the game's scripts call by a name, looked up without reading everything around them (values.c).
#include "../loader/so_loader.h"

void values_apply(const SoModule *scorpio);
void values_new_frame(void);                     // before each frame: what is kept is only good for one
