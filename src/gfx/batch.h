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

// For showing a part of the picture once more, from somewhere else (game/still.c). What is drawn between batch_keep(true) and (false) is remembered,
// also what lies up to EDGE outside the picture (1: exactly the picture)
#define BATCH_EDGE 1.2f
void batch_keep(bool on);
bool batch_is_kept(void);                        // all of it could be remembered, and its corners are still there
const char *batch_why_not_kept(void);            // or NULL
void batch_show_again(const float to[16]);       // row after row: what brings its places to where they are now
