#pragma once
// The game's own "Options" (behind the gear of its store), as far as they do anything on a Vita, for the START menu; the gear is
// put away. Its languages are in language.h. Left out: notices (a Vita gets none) and the page "Info" (web pages that are gone,
// an account, purchases).
#include "../loader/so_loader.h"
#include <stdbool.h>

enum { SOUND_MUSIC, SOUND_EFFECTS };
void options_apply(const SoModule *scorpio);
void options_frame(void);                        // once a frame, from the thread that draws
int options_volume(int which);                   // 0 to VOLUME_STEPS
void options_set_volume(int which, int step);    // at once, and kept as the game keeps it
bool options_asks(void);                         // "Confirm Donut Spend"
void options_set_asks(bool ask);
enum { VOLUME_STEPS = 9 };
