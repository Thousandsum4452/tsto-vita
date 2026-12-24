// The signs over buildings and characters in the town: money that is ready, jobs that are done.
//
// They hang under an object of their own (a controller with a list of BGMenuControllers), as the game's windows do under theirs. Each is an
// "IndicatorItem": a container with a button and a picture. The game moves it along with what it belongs to, also far outside the screen, where it
// isn't shown and can't be touched. So this list says where the next one is. What a tap on it does is left to the game.
#include "signs.h"
#include "farsigns.h"
#include "parts.h"
#include "../core/log.h"
#include <string.h>

#define SIGNS_FRAME 0x119789cu                   // void (signs, ...): once a frame. In it, from 4 to 8: the BGMenuControllers
static void (*g_frame)(char *, void *, void *, void *);
static char *g_signs;
static void frame(char *signs, void *a, void *b, void *c) {
    g_signs = signs;
    farsigns_begin();
    g_frame(signs, a, b, c);
    farsigns_end();
}

static Part *button_of(const Part *sign) {
    if (!sign || !(sign->kind & CONTAINER) || !sign->parts) return NULL;
    for (Part **q = sign->parts->first; q != sign->parts->last; q++) if (*q && ((*q)->kind & TOUCHED) && (*q)->owner) return *q;
    return NULL;
}
void signs_each(bool seen, void (*fn)(const Spot *sign, void *user), void *user) {
    if (!g_signs || !spots_known()) return;
    for (Part **at = AT(Part **, g_signs, 4); at != AT(Part **, g_signs, 8); at++) {
        if (!*at || !(*at)->parts) continue;
        for (Part **p = (*at)->parts->first; p != (*at)->parts->last; p++) {
            if (!*p || (seen && (!(*p)->visible || !(*p)->active))) continue;
            Part *b = button_of(*p);
            const Spot s = b ? spots_of(b) : (Spot){ 0 };
            if (s.part) fn(&s, user);
        }
    }
}
bool signs_where(const void *part, Spot *out) {
    if (!g_signs || !spots_known()) return false;
    for (Part **at = AT(Part **, g_signs, 4); at != AT(Part **, g_signs, 8); at++) {
        if (!*at || !(*at)->parts) continue;
        for (Part **p = (*at)->parts->first; p != (*at)->parts->last; p++) {
            Part *b = button_of(*p);
            if (!b || b != part) continue;
            farsigns_follow(*p);
            *out = spots_of(b);
            return out->part != NULL;
        }
    }
    return false;
}

void signs_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe92d4bf0u, 0xe28db018u, 0xe24dd020u, 0xe59080c0u };
    if (!m) return;
    if (memcmp((const void *)(m->base + SIGNS_FRAME), known, sizeof known)) {
        LOGW("pad", "\"collect\" finds nothing: the library is not the one it was written for (%#x %#x %#x %#x)", ((const unsigned *)(m->base + SIGNS_FRAME))[0],
             ((const unsigned *)(m->base + SIGNS_FRAME))[1], ((const unsigned *)(m->base + SIGNS_FRAME))[2], ((const unsigned *)(m->base + SIGNS_FRAME))[3]);
        return;
    }
    g_frame = (void (*)(char *, void *, void *, void *))so_hook_keep(m->base + SIGNS_FRAME, (void *)frame);
}
