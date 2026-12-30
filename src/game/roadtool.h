#pragma once
// Laying roads, pavements and paths without waiting (roadtool.c).
#include "../loader/so_loader.h"
#include "roadmap.h"

bool roads_known(const Map *m);                  // is it the kind of map this was written for? (roads.c)
const Map *roadtool_other_than(const Map *m, const Map *real);               // m, with only the blocks that have other pieces than the real map. Good until the next question
unsigned roadtool_puts_down(void);              // the number of the piece the tool puts down right now, or 0: until it is done no building goes anywhere
void roadtool_apply(const SoModule *scorpio);
