#pragma once
// How often the town gets its turn when frames are long (pace.c).
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stdint.h>

void pace_fast(bool on);                         // START > Performance mode
bool pace_is_fast(void);
void pace_steady(bool on);                       // START > Frame rate: never more than 30 a second
unsigned pace_steps(void);                       // only every so-manieth step of an animation is to be shown
void pace_apply(const SoModule *scorpio);
void pace_worked(uint32_t us);                   // what the game took for this frame
unsigned pace_screens(void);                     // each picture is to be seen for so many of the screen's (60 a second): 2 for an even 30
typedef struct { unsigned every, turns, ms, screens; float draws, again; } PaceCount;  // the town has its turn in every so-manieth frame now; its turns, and what they took; what drawing takes, ms, and drawing the town once more as it was
PaceCount pace_count(void);                      // since it was asked last
uint32_t pace_turn(void);                        // how many turns there were
bool pace_only_draws(void);                      // the town had no turn in this frame, it is only drawn
bool pace_had_turn(void);                        // in this frame, all of it or a part
bool pace_early(void);                      // somebody has his turn now, ahead of the frame in which the town is drawn anew: whoever asks for a place for a picture has to wait for that (pages.c)
void pace_can_halve(void);                       // the buildings' turn can be had by itself (faraway.c)
void pace_split(bool on);                       // the map is shown by a thread of its own (gfx/show.c): the town has its turn in every frame of the game, however long they are
