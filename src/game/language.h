#pragma once
// The game's language. It keeps it in its setting "language" and reads it when it starts. A language needs files of its own on the
// memory card; asked for one that isn't there, the game gives up with "can't connect to the server" at every start, and its own
// menu, where one could go back, is never reached again. So a language is only chosen here when its files are there, and one that
// is set without them is taken back to English before the game starts.
#include <stdbool.h>

enum { LANGUAGES = 16 };
const char *language_name(int i);
bool language_there(int i);                      // its files are on the card (as found by languages_check)
int language_now(void);                          // the one that is set
int language_started(void);                      // the one the game was started with
bool language_choose(int i);                     // false: its files aren't there. From the next start on
// Before the game starts: which are there; and back to English if the one that is set isn't. True: it was taken back
bool languages_check(void);
