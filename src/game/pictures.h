#pragma once
// The pictures of buildings that come near are read by a thread (pictures.c).
#include "../loader/so_loader.h"

void pictures_later(const void *name, float distance);                      // whoever asks for this one isn't drawn yet: nobody misses it for a moment
// The thread reads it, if it hasn't; is it there? (Only for what isn't in a page.) distance: the nearest comes first; NEXT_STEP: the next step of whoever moves
#define NEXT_STEP 2.5e5f                         // (after buildings up to 500 away: the distance is squared, and outside the picture it is over a million)
bool pictures_read_ahead(const void *all_pages, const void *name, float distance);
void pictures_new_frame(void);
void pictures_when_idle(bool (*work)(void));     // what the thread does when nobody waits for a picture, a little at a time; false: nothing
void pictures_wake(void);                        // there is something for it
bool pictures_put_in_album(const void *name);    // (only from there)
typedef struct { unsigned read, ms, waiting, at_once, missing, frames; } PicturesRead;       // read: by the thread, in so many ms; at_once: by the game, in its frame;
                                                 // missing: so many times something was to be drawn whose picture wasn't there yet, in so many frames
PicturesRead pictures_count(void);               // since it was asked last
void pictures_apply(const SoModule *scorpio);
