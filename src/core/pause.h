#pragma once
// Where the game is during a frame that takes long: its functions, the outermost first, read off its stack by the thread that watches. For pauses
// that none of the counted work (work.h) explains.
#include <stdint.h>

void pause_mark(void);                           // the thread that draws, right before it calls the game: the game's functions lie below this on the stack
int pause_chain(uint32_t *out, int most);        // where in its library each function goes on; how many were found
void pause_tell(unsigned busy_ms);               // a line in the log with them
