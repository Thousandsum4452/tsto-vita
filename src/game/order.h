#pragma once
// The order in which the buildings of a town are drawn (order.c).
#include "../loader/so_loader.h"
#include <stdint.h>

typedef struct Order Order;                      // the game's list, front to back
void order_apply(const SoModule *scorpio);
void order_ready(void *sorter);                  // a town has just opened: the first selection needn't sort all of it then
void order_new_frame(void);                      // before each frame
const uint32_t *order_changes(void);             // another number each time something is put into it
int order_slowly(Order *o, void *building, int depth, int *counter);         // as the game does it (bench/check_order.c)
