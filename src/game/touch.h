#pragma once
// From what the touch screen saw to what the game is told (touch.c).
#include <stdbool.h>
#include <stdint.h>

typedef struct { int id, x, y; } TouchPoint;     // id: the screen's own number for a finger; x, y on the game's screen

void touch_sample(uint64_t at, const TouchPoint *p, int n);      // what was on the screen at a moment, oldest first
void touch_finger(bool down, int x, int y);      // the finger of the buttons (pad.c): no sample lifts it
void touch_deliver(void);                        // before each frame: tells the game
// What the game is told of it (what: 0 down, 1 moves, 2 up): the place to say, and for a move the one before. false: nothing is said
bool touch_was_down(int finger, int *x, int *y);         // for the game: where. It has to be told that it went up there
bool touch_as_told(int what, int finger, int *x, int *y, int *was_x, int *was_y);
void touch_lift_all(void);                       // the game is about to stop looking: every finger goes up
