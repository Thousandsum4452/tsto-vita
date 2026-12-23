#pragma once
// Small fixes inside the game's library (patches.c, patches.S). Applied once the libraries are linked,
// before their constructors run.
#include "../loader/so_loader.h"

void patches_apply(const SoModule *scorpio);
// Switches the game's own log on (its lines arrive through AppCenterJava.Log); false if the library differs
bool patches_game_log(const SoModule *scorpio);
