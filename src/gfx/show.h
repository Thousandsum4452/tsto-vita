#pragma once
// The town's map shown by a thread of its own, as often as the screen wants, while the game is still at its next frame (show.c). START > Video > "Smooth map".
#include <stdbool.h>
#include <stdint.h>

// All of these: only the thread of the game
bool show_starts(bool steady);                   // from the next frame on; steady: never more than 30 a second. false: it can't be done
bool show_is_on(void);
bool show_can(void);                             // false: what the game shows just now couldn't be written down; it is tried again some seconds later
void show_begin_frame(void);                     // before the game draws
// After it has drawn. true: the thread shows it, and the game may go on. false: it was drawn as usual, and has to be shown as usual; then show_was_shown()
bool show_end_frame(void);
void show_was_shown(void);
void show_stops(void);                           // everything is as without it again. Before a menu, a save at the end, another town

typedef struct { unsigned shown, frames, direct, late, waited_ms, longest_ms; const char *why; } ShowCount;       // pictures shown; the game's frames that were written down, and that
                                                 // couldn't be (why: the last one); shown too late; how long the game had to wait for its frame to be shown; the longest between two pictures
ShowCount show_count(void);                      // since it was asked last
unsigned show_pictures(void);                    // shown in all (for the frame counter)
