#pragma once
// When the town is saved (saves.c).
#include "../loader/so_loader.h"

void saves_busy(void);                           // the player is doing something
void saves_soon(void);                           // now is a good moment
void saves_apply(const SoModule *scorpio);
