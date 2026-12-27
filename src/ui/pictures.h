#pragma once
// The user's own loading pictures: PNG or JPG files in <data>/customization/loading-pictures (later kinds of customization get folders beside it).
// The setting "loading-picture": "" for the game's own, "random" for another one of the folder at every start, or the name of a file.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { PICTURES_MOST = 38, PICTURE_NAME = 96 };
typedef char PictureName[PICTURE_NAME];
int pictures_list(PictureName *names);                      // by name, at most PICTURES_MOST; makes the folder when it is not there
const char *pictures_chosen(void);
void pictures_choose(const char *name);
bool pictures_for_this_run(char *path, size_t size);        // the one this run of the app loads with; false: the game's own
bool pictures_one(char *path, size_t size);                 // the one picked by name (not "random"): for the page on the home screen
// The picture in the file fills `to` (w x h, RGBA in memory): what is too much on two sides is left off
bool pictures_fill(const char *path, uint32_t *to, int w, int h);
const uint32_t *pictures_preview(const char *name);         // UI_PREVIEW_W x UI_PREVIEW_H, or NULL; until the next call
