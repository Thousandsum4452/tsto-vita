#pragma once
// What a loading reads from the packages one after the other, kept in that order in one file and read ahead from there in the next one (in_order.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

void in_order_start(uint32_t content);           // content: a number that is another one for other packages
void in_order_home(void);                        // the town is loaded once more: on the way home from the friends' map
bool in_order_way_home(void);                    // on the way, and with its file: nothing should come from anywhere else
void in_order_loaded(void);                      // it is on the screen: ends by itself in a few seconds
size_t in_order_get(int package, uint32_t at, void *to, size_t n);           // how much there was; 0: it has to come from its package
void in_order_add(int package, uint32_t at, const void *data, size_t n, size_t asked);           // it came from there: for the next time
void in_order_drop(void);                        // the game changes a package: none of it can be trusted any more
void in_order_end(void);                         // the town is open: closes the file, frees the memory
