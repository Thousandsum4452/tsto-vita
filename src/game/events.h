#pragma once
// The game's events (Christmas, Halloween, ...), and when they are: events.c.
#include "../loader/so_loader.h"
#include <stdbool.h>

void events_decide(void);                        // again, when another one was chosen before the town opens
void events_apply(const SoModule *scorpio);      // before the game reads its lists
// The choice, for the START menu; it counts from the game's next start
int events_count(void);
const char *events_name(int i);                  // 0: by the calendar
int events_chosen(void);
void events_choose(int i);
const char *events_now(void);                    // the one that is on in this run by the clock, or NULL
