#pragma once
// The speed test: a minute over the town, always the same way, and how many frames a second there were (tour.c).
#include <stdbool.h>

void tour_start(void);                           // it begins with the next frame in the town
void tour_stop(const char *why);
bool tour_on(void);
// Once a frame while it is on: that the map moves towards a place on the ground; and whether it is seen from far away. false: it is over
// most: how far towards that place in this frame at most (pixels); 0: there as fast as the map can
typedef struct { bool to_place, far; float place_x, place_z, most; } TourStep;
void tour_arrived(void);                         // the place of the last step is in the middle of the screen now
bool tour_frame(int width, TourStep *step);
const char *tour_says(void);                     // a line about it, now or for a while after it; NULL: nothing
const char *tour_result(void);                   // short, of the last one in this run; "" when there was none
