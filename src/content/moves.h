#pragma once
// How everybody moves, kept in memory (moves.c).
#include "../android/readfile.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef bool (*MovesPackage)(int number, RfPackage *p);
void moves_start(uint32_t content, int packages, MovesPackage which);        // the town is open. content: a number that is another one for other packages
bool moves_get(int package, uint32_t at, void *to, size_t n);                // false: it isn't one of these
void moves_drop(void);                           // the game changes a package
