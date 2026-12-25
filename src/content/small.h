#pragma once
// Every building's picture once more, a sixteenth as large and always in memory: it is shown, smoothed, until the real one is there (small.c).
#include <stdbool.h>
#include <stdint.h>

typedef struct { int pictures, kb; bool loaded; } SmallCount;
void small_start(uint32_t content);              // for this set of packages
bool small_load(void);                           // reads the file, once. false: that is done
bool small_has(uint64_t name);
bool small_is_full(void);                        // no more go in
// Pictures are as the graphics take them: 16 bits a point, four each for red, green, blue and alpha, the colours multiplied with alpha already
bool small_add(uint64_t name, const uint16_t *points, int w, int h);         // from one thread at a time, the same that loads
bool small_size(uint64_t name, int *w, int *h);                              // of the real one. false: there is none
bool small_draw(uint64_t name, uint16_t *points, int w, int h);              // as large as the real one. false: there is none, or it was of another size
SmallCount small_count(void);
void small_shrink(uint16_t *to, const uint16_t *from, int w, int h);         // (for the tests, too)
void small_grow(uint16_t *to, int w, int h, const uint16_t *from);
