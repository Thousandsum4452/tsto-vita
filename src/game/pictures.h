#pragma once
// The pictures of buildings that come near are read by a thread (pictures.c).
#include "../loader/so_loader.h"

void pictures_later(const void *name);           // whoever asks for this one isn't drawn yet: nobody misses it for a moment
void pictures_new_frame(void);
typedef struct { unsigned read, ms, waiting, at_once; } PicturesRead;        // read: by the thread, in so many ms; at_once: by the game, in its frame
PicturesRead pictures_count(void);               // since it was asked last
void pictures_apply(const SoModule *scorpio);
