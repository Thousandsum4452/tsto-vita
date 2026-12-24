#pragma once
// The buildings that are far from what is on the screen (faraway.c).
#include "view.h"
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stdint.h>

// The buildings of the town in play, by number; false: there is no such one. x and z: the middle of the ground it stands on
bool faraway_building(int i, float *x, float *z);
bool faraway_of_kind(const void *land, uintptr_t kind, void **building);     // one of this kind that is finished and not in store, or NULL. false: nobody knows
bool faraway_turns_outside(void);                // a building that isn't in the picture has its turn just now
Stand faraway_stand(const void *building);
bool faraway_not_seen_yet(void);                 // a building asks for a picture: it has had none up to now, so nobody misses it
void faraway_has_picture(void);                 // the one it asks for is in a page
void faraway_took(uint32_t us);                  // so long it took to get pictures for those that came near
void faraway_reach(bool short_one);              // how far around the picture everything is awake: less is faster
void faraway_apply(const SoModule *scorpio);
