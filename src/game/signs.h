#pragma once
// The signs over buildings and characters in the town: money that is ready, jobs that are done (signs.c).
#include "spots.h"

void signs_apply(const SoModule *scorpio);
// All in the town, also those far outside the screen (a big town has thousands); seen: only those that are on it
void signs_each(bool seen, void (*fn)(const Spot *sign, void *user), void *user);
bool signs_where(const void *part, Spot *out);   // false: it is gone
