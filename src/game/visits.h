#pragma once
// Where somebody with a job goes next (visits.c).
#include "../loader/so_loader.h"

void visits_apply(const SoModule *scorpio);
void visits_new_frame(void);                     // before each frame
