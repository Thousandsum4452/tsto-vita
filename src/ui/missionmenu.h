#pragma once
// Cheats > Missions of the START menu: a person, one of his missions, one of its parts, and there what to do with it (missionmenu.c)
#include "chooser.h"

typedef enum { MISSIONMENU_STAYS, MISSIONMENU_BACK, MISSIONMENU_GOES_ON } MissionAnswer;
bool missionmenu_open(void);                     // false: there are no missions to show
UiView *missionmenu_view(void);
MissionAnswer missionmenu_press(unsigned in, int where);
void missionmenu_close(void);                    // gives back the memory
