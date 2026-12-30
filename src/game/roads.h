#pragma once
// The maps of roads, rivers and paths, made anew once in place of once for every building (roads.c).
#include "../loader/so_loader.h"

extern void (*roads_check)(bool begin);         // for the bench (check_order.c): called before and after all is made once more, the game's way
bool roads_is_towns(const void *map);            // one of the ten? (game code changes those in ways nobody here hears of)
uint32_t roads_sum(void);                       // of all maps
void roads_apply(const SoModule *scorpio);
