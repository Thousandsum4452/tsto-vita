#pragma once
#include <stdbool.h>
// Many small drawings in one (batch.c). Put in front of the game's graphics calls when all tables are there
void batch_install(void);
void batch_program(unsigned program, bool texture, bool vertex_colour);       // this one can be joined: it has one of our own shaders
void batch_end_frame(void);                      // all that waits is drawn now. Before anything of ours is drawn, and before the picture is shown
typedef struct { unsigned frames, drawings, joined, left_out, calls, too_many, broken, corners, copied_kb; } BatchCount;     // corners: of all joined ones. too_many: no room for what is drawn. broken: its corners aren't all in its buffer. copied_kb: what is in the game's buffers, once more
BatchCount batch_count(void);                    // since the last time it was asked

// Between (true) and (false) whole pictures that the game puts into a page are copied by the other hand (core/hand.h). What they are copied from has to stay until it is done:
// give it back with hand_do() as well
void batch_aside(bool on);
void batch_squeezed(bool on);                    // and those in between are squeezed already (squeeze.h)

// For showing a part of the picture once more, from somewhere else (game/still.c). What is drawn between batch_keep(true) and (false) is remembered,
// also what lies up to EDGE outside the picture (1: exactly the picture)
#define BATCH_EDGE 1.2f
#define BATCH_REACH 1.1f                        // so far there is always something: of the ground less is drawn beside the picture
void batch_keep(bool on);
bool batch_is_kept(void);                        // all of it could be remembered, and its corners are still there
const char *batch_why_not_kept(void);            // or NULL
void batch_show_again(const float to[16]);       // row after row: what brings its places to where they are now

// A frame that is written down, to be shown by another thread as often as the screen wants (show.c). The first five: only the thread of the game
bool batch_split(bool on);                       // from now on (or no longer) somebody else calls the graphics too. false: no memory
bool batch_write(void);                          // the frame that begins now is written down. false: it can't be
bool batch_is_written(void);                     // it still is
void batch_seen_from(const float at[16]);        // from where the town of this frame is looked at
void batch_draw_directly(const char *why);       // what there is of it is drawn now, and the rest as usual. The graphics stay with the game until batch_end_direct()
bool batch_written(void);                        // the frame is over. true: it is in the list, and the lock is held for batch_hand_over(). false: it was drawn, or a part of it: show it as usual, then batch_end_direct()
void batch_hand_over(void);                      // it takes the place of the one that is shown; gives the lock back
void batch_hand_over_kept(void);                 // the same, and the lock stays with the caller: batch_unlock()
void batch_end_direct(void);
const char *batch_why_not_written(void);         // NULL: it was
void batch_lock(void);                           // for the other thread, around these two and everything else it does with the graphics
void batch_unlock(void);
bool batch_town_at(float at[16]);                // of the frame that is shown. false: there is none, or it has no town
bool batch_show(const float to[16]);             // draws it, the town and what goes with it brought by this to where they are to be seen
