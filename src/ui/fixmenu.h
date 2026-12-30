#pragma once
// "Fix missions": the card that comes once when a town opens, and Cheats > Fix missions (fixmenu.c). What is put right: game/missions.c
#include "chooser.h"

typedef enum { FIXMENU_STAYS, FIXMENU_LEAVES } FixAnswer;
bool fixmenu_wanted(void);                       // the main loop, in a town: is it time to ask? Once ever; not in a town that has only just begun
void fixmenu_open(bool asked);                   // asked: by itself, the player chose nothing yet. Else from Cheats
UiView *fixmenu_view(void);
FixAnswer fixmenu_press(unsigned in, int where);
void fixmenu_close(void);
