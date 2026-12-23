#pragma once
// Free donuts, from the START menu: the shop where they were sold for money is gone with EA's servers.
#include "../loader/so_loader.h"
void donuts_apply(const SoModule *scorpio);
bool donuts_give(int how_many);                  // between two frames, with a town open; false: not possible now
