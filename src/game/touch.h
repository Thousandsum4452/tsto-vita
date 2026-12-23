#pragma once
// From what the touch screen saw to what the game is told (touch.c).
#include <stdbool.h>
#include <stdint.h>

typedef struct { int id, x, y; } TouchPoint;     // id: the screen's own number for a finger; x, y on the game's screen

void touch_sample(uint64_t at, const TouchPoint *p, int n);      // what was on the screen at a moment, oldest first
void touch_finger(bool down, int x, int y);      // the finger of the buttons (pad.c): no sample lifts it
void touch_deliver(void);                        // before each frame: tells the game
void touch_lift_all(void);                       // the game is about to stop looking: every finger goes up
