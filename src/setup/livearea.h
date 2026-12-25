#pragma once
// The app's page on the Vita's home screen (its LiveArea): the VPK comes with a plain picture of our own. Once the game's files are there, the page
// gets the game's own title picture, put together on the console out of the user's copy.
#include <stdbool.h>

void livearea_prepare(void);                     // after setup and the content: a thread does it, once; after that it only looks whether the page still has it
bool livearea_frame(void);                       // in every frame of the thread that draws: writes down how far it is; false: nothing is going on
bool livearea_bubble(const char *file);          // a picture for the app's bubble, with the game's donut, for the user to put in; false: no such picture
bool livearea_make(const char *dir);             // the page's files (bg.png, startup.png, template.xml) into this folder; false: no such pictures
