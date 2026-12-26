#pragma once
// What the game reads from its packages while it loads, kept ready in one file (ready.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void ready_start(uint32_t content);              // content: a number that is another one for other packages
void ready_make_room(void);                      // once the graphics run
bool ready_get(int package, uint32_t at, void *dst, size_t n);           // false: it has to come from the card
void ready_add(int package, uint32_t at, const void *data, size_t n);    // it came from the card: for the next time
bool ready_is_full(void);                        // there was something that had no room in it (not in the first loading: that one asks for other pieces than all others)
void ready_drop(void);                           // the game changes a package: none of it can be trusted any more
bool ready_give_way(void);                       // no memory is left: writes the file now and frees all of it. false: there was nothing
void ready_loaded(void);                         // the town is open: writes the file if there is much new, frees the memory
