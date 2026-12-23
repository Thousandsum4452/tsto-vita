#pragma once
// The buildings that are far from what is on the screen (faraway.c).
#include "../loader/so_loader.h"

// The buildings of the town in play, by number; false: there is no such one. x and z: the middle of the ground it stands on
bool faraway_building(int i, float *x, float *z);
bool faraway_place(float x, float z);            // is it well outside the picture?
bool faraway_turns_outside(void);                // a building that isn't in the picture has its turn just now
void faraway_apply(const SoModule *scorpio);
