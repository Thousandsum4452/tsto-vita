#pragma once
// How often the town gets its turn when frames are long (pace.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void pace_fast(bool on);                         // START > Performance mode
unsigned pace_steps(void);                       // only every so-manieth step of an animation is to be shown
void pace_apply(const SoModule *scorpio);
typedef struct { unsigned every, turns, ms; } PaceCount;                       // the town has its turn in every so-manieth frame now; its turns, and what they took
PaceCount pace_count(void);                      // since it was asked last
bool pace_only_draws(void);                      // the town had no turn in this frame, it is only drawn
