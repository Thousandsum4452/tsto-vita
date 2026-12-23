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
