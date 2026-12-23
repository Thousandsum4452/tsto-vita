#pragma once
// Faster versions of the few functions of the game that its loading spends most of its time in (speed.c).
#include "../loader/so_loader.h"

void speed_apply(const SoModule *scorpio);
void speed_new_frame(void);                      // before each frame
