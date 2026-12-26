#pragma once
// The speed test: a minute over the town, always the same way, and how many frames a second there were (tour.c).
#include <stdbool.h>

void tour_start(void);                           // it begins with the next frame in the town
void tour_stop(void);
bool tour_on(void);
// Once a frame while it is on: how far the map moves (pixels), or that it goes to a place on the ground first; and whether it is seen from far away. false: it is over
typedef struct { float x, y; bool to_place, far; float place_x, place_z; } TourStep;
bool tour_frame(int width, TourStep *step);
const char *tour_says(void);                     // a line about it, now or for a while after it; NULL: nothing
const char *tour_result(void);                   // short, of the last one in this run; "" when there was none
