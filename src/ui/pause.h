#pragma once
// The START menu: what is in it and what the buttons do there (pause.c). menu.c gives it the buttons and shows what it says.
#include "chooser.h"
#include "../game/buttons.h"

typedef enum { PAUSE_STAYS, PAUSE_GOES_ON, PAUSE_RESTARTS, PAUSE_CLOSES } PauseAnswer;
void pause_open(void);
void pause_open_before(void);                    // the same menu before the game begins, from the towns: it GOES_ON back to them
void pause_town_opens(void);                     // size and event as they are set now are in use from here on
bool pause_starts_anew(void);                    // something was changed there that needs the app to start again
const UiView *pause_view(const char *corner);
PauseAnswer pause_press(unsigned in, int where); // UI_IN_...; where: what a finger touched, or UI_NOTHING
bool pause_wants_button(void);                   // "Controls" waits for a button of the Vita: it goes to pause_button() instead
void pause_button(PadButton button);

const char *pause_tip(unsigned n);               // a line about the buttons, as they are chosen now; every n is one, until the next call

// The settings that count from the next start
typedef struct { int width, height; } ScreenSize;
ScreenSize pause_game_size(void);                // the screen the game thinks of. The smaller, the bigger its buttons are
ScreenSize pause_picture_size(void);             // and how it is drawn
