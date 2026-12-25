#pragma once
// How big the game's windows and buttons are (size.c). They change at once, and the town stays as it is.
#include "../loader/so_loader.h"

enum { SIZES = 5 };
void size_apply(const SoModule *scorpio);
void size_want(int size);                        // 0: as the game makes them, up to SIZES - 1. Any time, on the thread that draws
int size_chosen(void);                           // the setting: START > Video > The game's buttons
void size_choose(int size);
void size_frame(void);                           // before each frame
int size_now(void);                              // what the game goes by at the moment. -1: it has no windows yet
float size_factor(int size);                     // how many times as big
float size_here(void);                           // the same, of now: a window's own measure times this is the screen's
