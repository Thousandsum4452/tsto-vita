#pragma once
// People and signs that nobody sees (unseen.c).
#include "../loader/so_loader.h"
#include <stdbool.h>

void unseen_frame(void);                         // before each frame
void unseen_turn(void);                          // before each turn of the town
bool unseen_needs_no_picture(void);              // somebody outside the picture has his turn just now
bool unseen_comes_in(void);                      // somebody who was outside it, or who is new
void unseen_apply(const SoModule *scorpio);
