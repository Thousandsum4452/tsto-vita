#pragma once
// Who gets a place in the pages with the town's pictures (pages.c).
#include "../loader/so_loader.h"

void pages_apply(const SoModule *scorpio);
void pages_tell(char *text, size_t n);           // for the log: how many places are wanted and how many there are, where it is tight
