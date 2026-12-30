#pragma once
// Small pictures out of the user's own copy of the game, for what we draw among its buttons (gameicons.c).
#include <stdbool.h>
#include <stdint.h>

typedef struct { uint32_t *pixels; int w, h; } GameIcon;                     // premultiplied, A8B8G8R8 as in ui/draw.h; pixels NULL: there is none
void gameicons_prepare(void);                    // before the game starts: reads its sheet of icons, and keeps the few that are used
GameIcon gameicon_money(void);
// A picture out of the game, by its file ("sidebar_homer.rgb"), UI_TILE_W by UI_TILE_H; false: there is none. Only while the game runs
bool gameicons_face(const char *name, uint32_t *tile);
// Such a picture as large as fits in w by h, for free(); pixels NULL: there is none. Only while the game runs
GameIcon gameicons_large(const char *name, int w, int h);
uint32_t gameicons_sheet(void);                  // by this gl_vita.c knows the sheet again when the game loads it; 0: it wasn't read
// The menu's signs (ui/player.h, UiTiles): writes them into this file, once; anew when it isn't there, or when more of the game's content has come since. packages: how many
// there are. Takes a second or two then
void gameicons_for_menu(const char *file, int packages);
