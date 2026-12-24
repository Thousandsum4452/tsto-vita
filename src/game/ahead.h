#pragma once
// The next picture of whoever moves is read before it is needed (ahead.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

bool ahead_moves(const void *name);              // is this the picture of an animation whose turn it is now?
void ahead_asks(const void *all_pages, const void *name);         // it asks for this one, and is to be seen: when it isn't there yet, `name` becomes the one before again
void ahead_apply(const SoModule *scorpio);
