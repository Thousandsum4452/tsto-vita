#pragma once
// The menus on the Vita: the towns, over the game's title picture while the game goes on loading, and the START menu. What they look
// like is src/ui/player.c, what they do src/ui/chooser.c and pause.c; here are the buttons, the touch screen and the display.
#include "screen.h"
#include <stdbool.h>

bool menu_prepare(void);                         // before vitaGL takes the memory; false: no menus (the reason is in the log)
void menu_towns(void);                           // the game has started: opens as soon as its picture is there. A thread does all of it
bool menu_leads(void);                           // from menu_towns() until the town is there: the title is passed by itself
bool menu_hides_game(void);                      // is one over the game's picture? Not when it was put away while the game loads
bool menu_is_open(void);                         // the towns, or how far the loading is, are on the screen: no touch for the game
void menu_sees(const Picture *p);                // every picture the game shows comes by here (on vitaGL's display thread)

typedef enum { MENU_GO_ON, MENU_RESTART, MENU_CLOSE } MenuAnswer;
bool menu_settle(void);                          // the main loop calls it before each frame: once a town is chosen, what was changed in "Options" gets
                                                 // into the game. false: the app has to start anew for it
bool menu_asks(void);                            // the main loop, once a frame: the question about the missions wants to be shown, with menu_pause(true)
MenuAnswer menu_pause(bool asks);                      // over the game's picture; the main loop waits meanwhile
