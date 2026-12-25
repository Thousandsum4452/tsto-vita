#pragma once
// Memory the graphics have to spare (spare.c).
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    void *(*take)(size_t n, size_t align); void (*give)(void *p);
    size_t (*size)(void *p);                     // 0 when it isn't from there
    void (*tell)(char *text, size_t n);          // how much of each kind is free, for the log
    size_t (*left)(void);                        // all kinds together
    void *(*take_fast)(size_t n, size_t align);               // only of the kind that the processor reads as fast as the heap
    void *(*take_slow)(size_t n);                // the other way round: of what the processor reads slowly, as long as there is plenty
} Spare;
void spare_provide(Spare s);                     // from now on there is some
void *spare_take(size_t n, size_t align);        // NULL: none
void *spare_take_fast(size_t n, size_t align);
void *spare_take_slow(size_t n);
size_t spare_size(void *p);                      // 0: it isn't from there
void spare_give(void *p);
void spare_tell(char *text, size_t n);
size_t spare_left(void);

// When there is none left either: something of ours that the game can do without (content/ready.c). false: it has nothing (any more)
void spare_when_empty(bool (*give_way)(void));
bool spare_empty(void);                          // the last way out: true when something was given back, so it is worth asking again
bool spare_is_short(void);                       // it came to that already, or nearly: whoever can do with less should
void spare_runs_short(void);                     // nearly (game_watch_memory)
