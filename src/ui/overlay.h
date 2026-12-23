#pragma once
// What is drawn over the game's picture when it is played with the buttons (overlay.c): the pointer, a frame around the button that is
// picked, and what the buttons do.
#include "draw.h"
#include "../game/pad.h"

void overlay_show(const PadView *v, int game_w, int game_h, bool tips);      // before every frame, by the game's thread
void overlay_draw(uint32_t *pixels, int stride, int w, int h);               // on the finished picture, by the thread that shows it
void overlay_money(const uint32_t *pixels, int w, int h);                    // the picture on "collect": from the user's copy of the game (gameicons.c)
