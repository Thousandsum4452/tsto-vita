#pragma once
// The START menu: what is in it and what the buttons do there (pause.c). menu.c gives it the buttons and shows what it says.
#include "chooser.h"
#include "../game/buttons.h"

typedef enum { PAUSE_STAYS, PAUSE_GOES_ON, PAUSE_RESTARTS, PAUSE_CLOSES } PauseAnswer;
void pause_open(void);
void pause_open_asking(void);                    // only the question about the missions (fixmenu.c), then back to the game
void pause_open_before(void);                    // the same menu before the game begins, from the towns: it GOES_ON back to them
void pause_town_opens(void);                     // the event as it is set now is in use from here on
bool pause_starts_anew(void);                    // something was changed there that needs the app to start again
const UiView *pause_view(const char *corner);
PauseAnswer pause_press(unsigned in, int where); // UI_IN_...; where: what a finger touched, or UI_NOTHING
bool pause_wants_button(void);                   // "Controls" waits for a button of the Vita: it goes to pause_button() instead
void pause_button(PadButton button);

const char *pause_tip(unsigned n);               // a line about the buttons, as they are chosen now; every n is one, until the next call

// Cheats > Missions, which starts any part of any mission, is for finding faults and can spoil a town. So it is hidden: "missions-menu=1" in settings.txt shows it, 0 hides
// it. Without that line it is off, but for a build made with "make OWNER=1", which writes the line at its first start
void pause_owner(void);

// The settings that count from the next start
typedef struct { int width, height; } ScreenSize;
ScreenSize pause_picture_size(void);             // how many points the game's picture has: all of the screen, or fewer
