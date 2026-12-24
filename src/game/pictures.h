#pragma once
// The pictures of buildings that come near are read by a thread (pictures.c).
#include "../loader/so_loader.h"

void pictures_later(const void *name, float distance);                      // whoever asks for this one isn't drawn yet: nobody misses it for a moment
bool pictures_read_ahead(const void *all_pages, const void *name);          // the thread reads it, if it hasn't; is it there? (Only for what isn't in a page)
void pictures_new_frame(void);
typedef struct { unsigned read, ms, waiting, at_once, missing, frames; } PicturesRead;       // read: by the thread, in so many ms; at_once: by the game, in its frame;
                                                 // missing: so many times something was to be drawn whose picture wasn't there yet, in so many frames
PicturesRead pictures_count(void);               // since it was asked last
void pictures_apply(const SoModule *scorpio);
