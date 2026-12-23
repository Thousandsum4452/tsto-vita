#pragma once
// The game server ("Mayhem"), answered by the built-in server: the player's id, the town and its
// currency, kept on the memory card. See town.c.
#include "http.h"
#include <stdbool.h>

#define TOWN_HOST "mayhem.tsto.local"

// Answers q if it is one of the game server's requests written so far; false if not.
bool town_handle(const HttpRequest *q, HttpResponse *s);

// How many times the town has been saved since the app started, and whether the game has a town this
// session (sent to it or received from it): closing the app waits for the save the pause starts.
unsigned town_saves(void);
bool town_not_saved(void);                       // the memory card did not take the last save
bool town_in_play(void);
bool town_is_big(void);                          // the one sent to the game: thousands of buildings, so memory will be short

