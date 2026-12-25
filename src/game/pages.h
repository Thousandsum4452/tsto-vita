#pragma once
// Who gets a place in the pages with the town's pictures (pages.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

// Is this picture in a page? Only to be asked in the town's turn: there all places are free, with what was in them. (In the first half of one, pace.c: was it in the turn before, or
// has it come since?)
bool pages_have(const void *all_pages, const void *name);
void pages_got(const void *name);                // it has just come into one
void pages_ask(const void *name, uint32_t distance);                       // a building asks for its own picture, as it does in its turn (distance: a float's bits)
void pages_ask_now(void);                        // the places are free again: those who asked in the first half of the turn get theirs
void pages_apply(const SoModule *scorpio);
void pages_tell(char *text, size_t n);           // for the log: how many places are wanted and how many there are, where it is tight
