#pragma once
// The buildings of one kind, and one by its number (buildings.c).
#include "../loader/so_loader.h"

void buildings_apply(const SoModule *scorpio);
void buildings_new_frame(void);                  // before each frame
