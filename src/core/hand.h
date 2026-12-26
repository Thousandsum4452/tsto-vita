#pragma once
// A second hand for the thread that draws: work that has to be done by the end of the frame, but not by itself (hand.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { HAND_ARGS = 48 };
// Does it on another core, one after the other in the order they were given; args (up to HAND_ARGS bytes) are copied. When there is no such thread it is done here and now.
// weight: how much work it is, compared with others of the same kind (0: next to nothing)
void hand_do(void (*work)(const void *args), const void *args, size_t n, uint32_t weight);
uint32_t hand_left_us(void);                     // so long what is still to be done will take, from how long the same kind took before
void hand_wait(void);                            // until all is done. Before the graphics get what was made
typedef struct { unsigned done, busy_ms, waited_ms; } HandCount;             // waited: how long the thread that draws had to
HandCount hand_count(void);
