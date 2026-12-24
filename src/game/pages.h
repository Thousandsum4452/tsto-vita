#pragma once
// Who gets a place in the pages with the town's pictures (pages.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

bool pages_have(const void *all_pages, const void *name);         // is this picture in a page? Only to be asked in the town's turn: there all places are free, with what was in them
void pages_apply(const SoModule *scorpio);
void pages_tell(char *text, size_t n);           // for the log: how many places are wanted and how many there are, where it is tight
