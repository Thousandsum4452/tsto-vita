#pragma once
// The game played by remote control (BENCH_CONTROL=FILE, bench/control.sh)
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

bool control(const char *path);                  // once a frame; false: "quit"
bool control_part(void);                          // "part" was asked for: another part of the cost counter
uintptr_t scorpio_base(void);                    // where the game's library is

// MENU=1: the app's own menus are played from the same file (bench/gpu/console.c)
#include "../src/game/pad.h"
void control_menu(void);                         // goes on in the file; while a menu waits for something, no frames come
PadState control_pad(void);                      // what is held now
bool control_touch(int *x, int *y);              // a finger on the console's screen (960x544)
