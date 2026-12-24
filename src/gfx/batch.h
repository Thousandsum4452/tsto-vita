#pragma once
#include <stdbool.h>
// Many small drawings in one (batch.c). Put in front of the game's graphics calls when all tables are there
void batch_install(void);
void batch_program(unsigned program, bool texture, bool vertex_colour);       // this one can be joined: it has one of our own shaders
void batch_end_frame(void);                      // all that waits is drawn now. Before anything of ours is drawn, and before the picture is shown
typedef struct { unsigned frames, drawings, joined, left_out, calls, too_many, copied_kb; } BatchCount;     // too_many: no room for what is drawn. copied_kb: what is in the game's buffers, once more
BatchCount batch_count(void);                    // since the last time it was asked
