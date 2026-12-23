#pragma once
// What the menus do at the start, without a picture, buttons or a clock of their own (chooser.c): which town, and how far the
// loading is. menu.c gives them the buttons and shows what they say. The START menu is in pause.c.
#include "player.h"

enum { UI_IN_UP = 1, UI_IN_DOWN = 2, UI_IN_YES = 4, UI_IN_BACK = 8, UI_IN_NEW = 16, UI_IN_COPY = 32, UI_IN_DELETE = 64, UI_IN_LEFT = 128, UI_IN_RIGHT = 256, UI_IN_START = 512 };
unsigned ui_from_touch(UiView *v, int where);    // what player_touched() said, as such a button; a row gets picked by it
bool ui_move(UiView *v, unsigned in);            // up and down

void chooser_open(void);
const UiView *chooser_view(const char *corner);
bool chooser_press(unsigned in, int where);      // true: a town has been chosen (towns_choose() was called). where: touched, or UI_NOTHING
bool chooser_wants_options(void);                // "Options" was chosen: once
void chooser_take(void);                         // chooses the one that is picked, as if the user had
bool chooser_untouched(void);                    // no button yet: the user may not even be there

// The loading: two parts, up to the game's question for its town and from there on. How long each took is kept in the
// settings, for the next time.
void loading_start(uint64_t now);                // the game starts (milliseconds)
void loading_asked(uint64_t now);                // the first part is over
void loading_done(uint64_t now);                 // the town is on the screen
const UiView *loading_view(uint64_t now, const char *name);
