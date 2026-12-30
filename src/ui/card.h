#pragma once
// A cartoon card over the game, for a question of the app's own: a helper, large letters, a few lines and two buttons (card.c). It is drawn instead of the player
// when a UiView has one (player.c): its rows are the buttons, side by side.
#include "draw.h"
#include "player.h"

enum { CARD_BIG = 2, CARD_LINES = 4 };
typedef enum { CARD_OOPS, CARD_FIXED, CARD_FIX } CardHead;                    // the large letters (tools/ui/make_card.py)
typedef struct UiCard {
    CardHead head;
    Sprite who;                                  // who stands at the left; pixels NULL: the app's own helper
    bool glad;                                   // the helper, and the colour behind
    const char *big[CARD_BIG];                   // what it is about
    const char *line[CARD_LINES];                // with a dot before each; NULL: none
    const char *count;                           // on a label of its own, or NULL
    const char *foot;
} UiCard;

void card_draw(const Canvas *c, const UiView *v);
int card_touched(const UiView *v, int x, int y);         // a button, or UI_NOTHING
