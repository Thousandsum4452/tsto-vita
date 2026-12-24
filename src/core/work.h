#pragma once
// What the slow frames of the game were spent on. The places that do such work count it (files, unpacking, pictures,
// sounds, shaders; the town's turn, what is handed to the graphics, and the waiting for them at the end); a frame that took long gets a line in the log with its share of each.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef enum { WORK_FILES, WORK_UNPACK, WORK_PICTURES, WORK_SOUNDS, WORK_SHADERS, WORK_MAPS, WORK_TURN, WORK_DRAWING, WORK_SHOWING, WORK_KINDS } WorkKind;

void work_main_thread(void);                     // called by the thread that draws: only its work holds a frame up
bool work_is_main_thread(void);
uint64_t work_begin(void);
void work_end(WorkKind kind, uint64_t begun, size_t bytes);
void work_file(const char *path);                // the last file opened (for that line)
void work_frame(uint32_t took_us);               // a frame is over
