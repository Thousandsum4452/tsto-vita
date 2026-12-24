#pragma once
// The parts the game's windows are made of, as they lie in its memory. For spots.c, hud.c and signs.c.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct Part Part;
typedef struct { Part **first, **last; } Parts;
typedef struct { float left, top, front, right, bottom, back; } Box;
struct Part {                                    // BGMenuObject, and what is made from it
    const uintptr_t *functions;
    float place[16];                             // 4: where it stands in what it is in, by rows: [3] to the right, [7] down
    uint8_t a[36];
    const void *owner;                           // 104: of something that can be touched; NULL: it can't be, now
    Part *parent;
    uint8_t b[4];
    uint32_t name;                               // 116
    uint8_t c[12];
    uint32_t kind;                               // 132: the bits below
    uint8_t d[25];
    bool visible, hidden, e[2], active;          // 161, 162, 165
    uint8_t f[10];
    union { Parts *parts; Box box; };            // 176: of a container; or where it can be touched, in its own measure
};
enum { CONTAINER = 2, TOUCHED = 4, LIST = 0x44, SLIDER = 0x104, PAGES = 0x304, DRAGGED = 0x400 };         // DRAGGED: a button that can be pulled as well
_Static_assert(offsetof(Part, owner) == 104 && offsetof(Part, name) == 116 && offsetof(Part, kind) == 132 && offsetof(Part, visible) == 161 &&
               offsetof(Part, active) == 165 && offsetof(Part, parts) == 176, "the game's layout");
enum { IS_GRAPHIC = 8, IS_RECT = 0x30, BUTTON = 0x24, WHAT = 0x1ff, BIG_AS = 180 };              // a picture, a plain area; at BIG_AS of both: how wide and how high
#define AT(type, part, place) (*(type *)(void *)((char *)(part) + (place)))
typedef struct { Part *part; uint32_t a[3]; } Page;

#define WINDOWS 0x1a459f4u                       // the game's MenuManager; its controller is at 688
