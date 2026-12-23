#pragma once
// How often the town gets its turn when frames are long (pace.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void pace_apply(const SoModule *scorpio);
bool pace_only_draws(void);                      // the town had no turn in this frame, it is only drawn
