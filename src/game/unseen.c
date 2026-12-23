// People and signs that nobody sees.
//
// In every frame each person of the town decides what to do next and takes a step, wherever he is; in the biggest town that is a sixth of the time.
// Those well outside the picture get their turn in every fourth frame, with the time of all four, as the buildings do (faraway.c).
//
// And in every frame every part of every window, and of every sign over a building, is asked: are you to be seen? Then your picture is
// needed, else it is given back. There are thousands of signs, and nearly all are out of sight. What isn't to be seen is asked in every eighth frame,
// with all that is in it. So a picture is given back a moment later; one that is needed comes at once, as always.
#include "unseen.h"
#include "faraway.h"
#include "../core/log.h"
#include <stdbool.h>
#include <string.h>

enum { TURNS = 4, ASKED = 8, PLACE = 27, SHOWN = 161 };                      // PLACE: in a person's table of functions; SHOWN: in a part of a window
static uint32_t g_frame;
static uint32_t number_of(const void *p) { return (uint32_t)((uintptr_t)p >> 4) * 2654435761u >> 16; }

// ---- people ------------------------------------------------------------------------------------------------------------------
typedef struct { const uintptr_t *functions; } Person;
enum { PEOPLE = 4096 };
static struct { const Person *who; float waited; } g_people[PEOPLE];         // two in one row: then the one who comes gets his turn now
static void (*g_person)(Person *p, uint32_t seconds);                        // (a float, in an integer's register)
static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
static uint32_t as_bits(float f) { uint32_t bits; memcpy(&bits, &f, sizeof bits); return bits; }

static void person(Person *p, uint32_t seconds) {
    const uint32_t k = number_of(p);
    float *const waited = &g_people[k % PEOPLE].waited, all = as_float(seconds) + (g_people[k % PEOPLE].who == p ? *waited : 0);
    if (g_people[k % PEOPLE].who != p) { g_people[k % PEOPLE].who = p; *waited = 0; g_person(p, seconds); return; }
    if ((k ^ g_frame) % TURNS && all < 1.5f) {
        float at[3] = { 0 };
        ((void (*)(Person *, float *))p->functions[PLACE])(p, at);
        if (faraway_place(at[0], at[2])) { *waited = all; return; }
    }
    *waited = 0;
    g_person(p, as_bits(all));
}

// ---- windows and signs ---------------------------------------------------------------------------------------------------------
typedef void (*Ask)(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen);
static Ask g_box, g_button;
static bool can_wait(const void *part, uint32_t seen) { return !(seen && ((const uint8_t *)part)[SHOWN]) && (number_of(part) ^ g_frame) % ASKED; }
static void box(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen) { if (!can_wait(part, seen)) g_box(part, say, matrices, a, b, seen); }
static void button(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen) { if (!can_wait(part, seen)) g_button(part, say, matrices, a, b, seen); }

void unseen_frame(void) { g_frame++; }

#define PERSON 0xeef710u
#define BOX 0x130eeecu
#define BUTTON 0x1308940u
void unseen_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { PERSON, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b04u } }, { BOX, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd05cu, 0xe1a07000u } },
        { BUTTON, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu, 0xe1a07000u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "people and signs out of sight get their turn in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_person = (void (*)(Person *, uint32_t))so_hook_keep(m->base + PERSON, (void *)person);
    g_box = (Ask)so_hook_keep(m->base + BOX, (void *)box);
    g_button = (Ask)so_hook_keep(m->base + BUTTON, (void *)button);
    LOGI("patch", "people and signs out of sight get their turn now and then");
}
