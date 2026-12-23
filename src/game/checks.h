#pragma once
// What the game checks again and again after every event, for quests and for the shop (checks.c).
#include "../loader/so_loader.h"

void checks_apply(const SoModule *scorpio);
void checks_new_frame(void);                     // before each frame
