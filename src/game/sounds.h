#pragma once
// The sounds of buildings and places, and the music: read once, by a thread of their own (sounds.c).
#include "../loader/so_loader.h"

void sounds_apply(const SoModule *scorpio);

typedef struct { unsigned there, players, kb, read, ms, at_once, shared, waited, too_many; } SoundCount;
SoundCount sounds_count(void);                   // for the log: what is there, and what was done since the last time
