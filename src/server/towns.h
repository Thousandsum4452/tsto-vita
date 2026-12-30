#pragma once
// The towns on this memory card, one folder each: <data>/towns/NAME/ (towns.c). One of them is played.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
    char name[48];               // its folder
    bool started;                // there is a saved town in it (else: a new one when it is opened)
    unsigned level, money;
    long long donuts;
    int64_t saved_at;            // seconds since 1970, 0 never
} Town;

int towns_list(Town *out, int max);              // the one saved last first
void towns_choose(const char *name);             // the one to play: remembered for the next start too

// Choosing while the game loads: from towns_ask() on, the server keeps the game's question for its town until towns_choose().
// The game gives such a question 15 seconds, but only counts them while it runs: so when towns_wanted() says that it
// waits for the answer, the main loop stops until there is one.
void towns_ask(void);
bool towns_decided(void);
bool towns_wanted(void);
bool towns_served(void);                         // the game has got it
void towns_wait(void);                           // the server's side of it
const char *towns_chosen(void);                  // its name; the first call makes one when there is none
void towns_file(char *out, size_t n, const char *file);   // the path of one of its files
void *towns_read(const char *file, size_t *n);   // that file as a whole (malloc'd), or NULL

bool towns_new(char *name, size_t n);            // an empty one: "Town 3"
bool towns_copy(const char *from, char *name, size_t n);  // "Town 1 copy"
bool towns_copy_as(const char *from, const char *word, char *name, size_t n);          // "Town 1 WORD"
// A copy for trying things out ("Town 1 test"): from now on that one is played and saved, and the town itself stays as it was saved last
bool towns_is_test(void);
bool towns_make_test(void);
bool towns_delete(const char *name);
