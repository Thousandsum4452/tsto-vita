#pragma once
// Small files that must not get lost: written beside the old one, which goes when the new one is whole (safely.c).
#include <stdbool.h>
#include <stdio.h>

typedef struct { FILE *f; char path[512]; } Safely;
FILE *safely_begin(Safely *s, const char *path); // for writing; NULL: it can't be written
bool safely_end(Safely *s);                      // false: it wasn't whole (memory card full?), and the old one is still there
FILE *safely_read(const char *path);
