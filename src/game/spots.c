// What can be tapped on the game's screen now.
//
// All of the game's windows hang under one object, a BGMenuController: containers in containers, and in them pictures, texts and things
// that can be touched. When a finger comes down the game goes through them in order, and asks each one that can be touched
// whether that is on it (libscorpio 0x1304f44). Here the same way is gone without a finger, and the place of each is noted down.
// So the buttons of the Vita can go from one to the next in every window there is, also in ones nobody has thought of.
//
// The signs in the town itself, over buildings, hang under another object (0x1198400) and are not looked for here: they are
// tapped where they are, like the buildings.
#include "spots.h"
#include "parts.h"
#include "../core/log.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define PLACE_OF 0x1303f38u                      // void (part, float place[16]): puts all the shifts above it together
#define NAMES 0x1a45a8cu                         // all names there are: a list of texts; a name is its number in it
#define NUMBER_OF_NAME 0x12daea4u                // uint32_t (const char *name, size_t length)
static uintptr_t g_base;

typedef struct { Spot *out; int n, most, list; } Search;

Spot spots_of(Part *p) {
    float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    ((void (*)(Part *, float *))(g_base + PLACE_OF))(p, m);
    const Box *b = &p->box;
    float x0 = m[0] * b->left + m[1] * b->top + m[3], y0 = m[4] * b->left + m[5] * b->top + m[7];
    float x1 = m[0] * b->right + m[1] * b->bottom + m[3], y1 = m[4] * b->right + m[5] * b->bottom + m[7];
    if (x1 < x0) { float t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { float t = y0; y0 = y1; y1 = t; }
    if (!(x1 - x0 >= 2 && y1 - y0 >= 2 && x0 > -1e5f && y0 > -1e5f && x1 < 1e5f && y1 < 1e5f)) return (Spot){ 0 };
    return (Spot){ (int)x0, (int)y0, (int)(x1 - x0), (int)(y1 - y0), false, -1, (p->kind & (PAGES | DRAGGED)) == SLIDER, p, p->name };
}
// What is seen of a button is mostly smaller than what a finger can hit: "Place" is a bar of 24 pixels in an area of 90. A button holds what it is drawn
// with itself: a picture and what lies on it, once more for when it is pressed. Some have nothing of their own; then their pictures stand beside them, in
// the same container or in containers there, and those count that lie within the area.
// Where a picture is hung is in it as well: by its upper left corner, by another edge, or by its middle (0x130cdc4).
enum { ITS_PICTURE = 244, ON_IT = 256, ON_IT_ELSE = 260, HUNG = 232, BY_RIGHT = 1, BY_MIDDLE = 2, BY_BOTTOM = 8, BY_MIDDLE_DOWN = 16, DEEP = 4, NEAR = 6 };
typedef struct { const Spot *in; bool anywhere; const Spot *under; float x0, y0, x1, y1; } Seen;             // under: only what this lies on as a whole
static void look_at_picture(Seen *s, const Part *p, const float above[16], int depth) {
    if (!p || !p->visible || p->hidden || depth > DEEP) return;
    float m[16];                                 // where it stands: the place of what it is in, and then its own
    for (int row = 0; row < 16; row += 4)
        for (int k = 0; k < 4; k++) m[row + k] = above[row] * p->place[k] + above[row + 1] * p->place[4 + k] + above[row + 2] * p->place[8 + k] + above[row + 3] * p->place[12 + k];
    const uint32_t what = p->kind & WHAT;
    if (what == CONTAINER && p->parts) for (Part **at = p->parts->first; at != p->parts->last; at++) if (*at && (*at)->active) look_at_picture(s, *at, m, depth + 1);
    if (what != IS_GRAPHIC && what != IS_RECT) return;
    const float w = AT(float, p, BIG_AS), h = AT(float, p, BIG_AS + 4);
    if (!(w >= 3 && h >= 3 && w < 2000 && h < 2000)) return;
    const uint32_t hung = what == IS_GRAPHIC ? AT(uint32_t, p, HUNG) : 0;
    const float ax = m[3] - m[0] * w * (hung & BY_RIGHT ? 1 : hung & BY_MIDDLE ? 0.5f : 0), bx = ax + m[0] * w;
    const float ay = m[7] - m[5] * h * (hung & BY_BOTTOM ? 1 : hung & BY_MIDDLE_DOWN ? 0.5f : 0), by = ay + m[5] * h;
    const float x0 = ax < bx ? ax : bx, x1 = ax < bx ? bx : ax, y0 = ay < by ? ay : by, y1 = ay < by ? by : ay;
    if (!s->anywhere && (x0 < (float)(s->in->x - NEAR) || y0 < (float)(s->in->y - NEAR) || x1 > (float)(s->in->x + s->in->w + NEAR) || y1 > (float)(s->in->y + s->in->h + NEAR))) return;
    if (s->under && (x0 > (float)s->under->x + 1 || y0 > (float)s->under->y + 1 || x1 < (float)(s->under->x + s->under->w - 1) || y1 < (float)(s->under->y + s->under->h - 1))) return;
    if (s->x0 > x0) s->x0 = x0;
    if (s->y0 > y0) s->y0 = y0;
    if (s->x1 < x1) s->x1 = x1;
    if (s->y1 < y1) s->y1 = y1;
}
// Not something that fills the screen; and when it only stands beside the button, not just a small sign on it. The button's own picture may be as small
// as it likes: the arrow back in the corner of each window is 17x12 in an area of 44x44.
static bool is_shape(const Seen *s, const Spot *button, bool own) {
    const float w = s->x1 - s->x0, h = s->y1 - s->y0;
    return (own ? w >= 6 && h >= 6 : w >= 16 && h >= 12 && w * h * 8 > (float)(button->w * button->h)) && w < (float)(button->w * 2 + 40) && h < (float)(button->h * 2 + 40);
}
static Spot around(const Spot *button, const Seen *s) {
    Spot one = *button;
    one.x = (int)s->x0;
    one.y = (int)s->y0;
    one.w = (int)(s->x1 - s->x0);
    one.h = (int)(s->y1 - s->y0);
    return one;
}
static void place_of(const Part *p, float m[16]) {
    memset(m, 0, 16 * sizeof *m);
    m[0] = m[5] = m[10] = m[15] = 1;
    ((void (*)(const Part *, float *))(g_base + PLACE_OF))(p, m);
}
static Seen look_beside(const Spot *button, const Spot *under) {              // at what is in the same container
    Seen s = { button, false, under, 1e6f, 1e6f, -1e6f, -1e6f };
    const Part *p = button->part, *in = p->parent;
    float m[16];
    if (!in || !in->parts) return s;
    place_of(in, m);
    for (Part **at = in->parts->first; at != in->parts->last; at++) if (*at && (*at)->active) look_at_picture(&s, *at, m, 0);
    return s;
}
Spot spots_seen(const Spot *button) {
    const Part *p = button->part;
    if (!g_base || !p) return *button;
    float m[16];
    Seen s = { button, true, NULL, 1e6f, 1e6f, -1e6f, -1e6f };
    if ((p->kind & WHAT) == BUTTON || (p->kind & (TOUCHED | DRAGGED)) == (TOUCHED | DRAGGED)) {
        place_of(p, m);
        look_at_picture(&s, AT(const Part *, p, ITS_PICTURE), m, 0);
        look_at_picture(&s, AT(const Part *, p, ON_IT), m, 0);
        // What lies on it the other time, pressed: mostly the same place. Where it is beside the first, this is a switch with two boxes, and the frame goes round both
        Seen other = { button, true, NULL, 1e6f, 1e6f, -1e6f, -1e6f };
        look_at_picture(&other, AT(const Part *, p, ON_IT_ELSE), m, 0);
        if (other.x1 > other.x0 && s.x1 > s.x0 && (other.x0 > s.x1 || other.x1 < s.x0)) {
            if (s.x0 > other.x0) s.x0 = other.x0;
            if (s.x1 < other.x1) s.x1 = other.x1;
        }
    }
    if (is_shape(&s, button, true)) {
        const Spot its = around(button, &s);
        s = look_beside(button, &its);           // (the tile it lies on, if it does: the book of tasks)
        return is_shape(&s, button, true) ? around(button, &s) : its;
    }
    s = look_beside(button, NULL);
    return is_shape(&s, button, false) ? around(button, &s) : *button;
}
static void add(Search *s, Part *p, bool list) {
    if (s->n >= s->most) return;
    Spot one = spots_of(p);
    if (!one.part) return;
    one.list = list;
    one.in_list = s->list;
    s->out[s->n++] = one;
}
static void walk(Search *s, const Part *container, int depth) {
    if (!container || !container->parts || depth > 24) return;
    for (Part **at = container->parts->first; at != container->parts->last; at++) {
        Part *p = *at;
        if (!p || !p->active || !p->visible || p->hidden) continue;
        const int outer = s->list, before = s->n;
        const bool list = (p->kind & LIST) == LIST && !AT(uint8_t, p, 332), pages = (p->kind & PAGES) == PAGES && !AT(uint8_t, p, 308);
        if (p->kind & TOUCHED) {
            if (p->owner) add(s, p, list || pages);
            if ((list || pages) && s->n > before) s->list = before;
        } else if (p->kind & CONTAINER) walk(s, p, depth + 1);
        if (list) walk(s, AT(Part *, p, 264), depth + 1);
        if (pages) for (const Page *g = AT(Page *, p, 268); g != AT(Page *, p, 272); g++) walk(s, g->part, depth + 1);
        s->list = outer;
    }
}

int spots_find(Spot *out, int most) {
    Search s = { out, 0, most, -1 };
    if (!g_base) return 0;
    const char *windows = *(char **)(g_base + WINDOWS);
    if (windows) walk(&s, AT(Part *, windows, 688), 0);
    return s.n;
}

uint32_t spots_number(const char *name) {
    return g_base ? ((uint32_t (*)(const char *, size_t))(g_base + NUMBER_OF_NAME))(name, strlen(name)) : 0;
}
const char *spots_name(const Spot *s) {
    struct { const char **first, **last; } *names = g_base ? *(void **)(g_base + NAMES) : NULL;
    return names && s->name < (size_t)(names->last - names->first) ? names->first[s->name] : "";
}

bool spots_known(void) { return g_base != 0; }
void spots_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { PLACE_OF, { 0xe92d4830u, 0xe28db008u, 0xe24dd040u, 0xe1a05000u } }, { 0x1304f44u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd024u, 0xe3a04000u } } };
    if (!m) return;
    for (int i = 0; i < 2; i++) {
        if (!memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) continue;
        LOGW("pad", "the game's buttons can't be found: the library is not the one it was written for");
        return;
    }
    g_base = m->base;
}
