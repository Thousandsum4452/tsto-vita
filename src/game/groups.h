#pragma once
// Finding all of one kind in one of the game's long lists, without going through it each time (groups.c).
#include <stdbool.h>
#include <stdint.h>

// The game's lists are std::deque: blocks of 64 pointers, and where each block is
enum { BLOCK = 64 };
typedef struct { void **at, **first, **last, ***block; } Place;
typedef struct { Place begin, end; } Places;
int places_count(const Places *p);

typedef struct { uintptr_t key; int from, n; } Group;
typedef struct {
    int asked;                                   // so often in this frame
    bool filled;                                 // in this frame
    void **begin, **end, *first, *last;          // how the list looked then
    uintptr_t first_key, last_key;
    uint32_t changes;
    void **it, ***blocks;                        // all, one group after the other, and where each block of 64 is
    Group *row;                                  // a table; n 0: an empty row
    int *group_of;
    int room, rows, idle;                        // idle: so many frames nobody asked
} Groups;
typedef uintptr_t (*KeyOf)(void *it);

// Those of `all` with that key, in the same order, as a list of the game's kind. false: go through the whole list (it is short, or the first question
// in this frame, or there is no memory). `changes`: a number that is another one after a change that the list's ends don't show
bool groups_only(Groups *g, const Places *all, uint32_t changes, KeyOf key_of, uintptr_t key, Places *only);
void groups_new_frame(Groups *g);
