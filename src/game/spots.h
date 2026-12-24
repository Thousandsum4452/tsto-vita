#pragma once
// What can be tapped on the game's screen now: its buttons, in every window it has (spots.c).
#include "../loader/so_loader.h"
#include <stdint.h>

typedef struct {
    int x, y, w, h;                              // on the game's screen; may be outside it, in a list that can be moved
    bool list;                                   // not a button but a list, to be moved with a finger; its buttons come after it
    int in_list;                                 // the number of the list a button is in, or -1
    bool slider;
    const void *part;                            // the game's object: the same one is the same button
    uint32_t name;                               // what the game calls it, as a number (spots_number). Rows of buttons that the game's code makes have
                                                 // no names: 22152 and up in the list of tasks, 23153 and up at the lower right (pad.c)
} Spot;

void spots_apply(const SoModule *scorpio);
bool spots_known(void);                          // the library is the one this was written for
struct Part;
Spot spots_of(struct Part *part);                // where one part is, whether it can be seen or not
Spot spots_seen(const Spot *button);             // where its pictures are: what a finger can hit is often much larger
int spots_find(Spot *out, int most);
uint32_t spots_number(const char *name);         // the game's number for a name; the text must stay where it is
const char *spots_name(const Spot *s);           // for the log: also buttons without a name may show one here
