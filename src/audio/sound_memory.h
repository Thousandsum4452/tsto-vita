#pragma once
// Memory of its own for the sound library (sound_memory.c)
#include <stddef.h>

typedef struct { size_t used, most, elsewhere; unsigned refused; } SoundMemory;                   // in bytes; elsewhere: outside the pool, now
SoundMemory sound_memory(void);
