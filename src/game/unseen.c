// People and signs that nobody sees.
//
// In every frame each person of the town decides what to do next and takes a step, wherever he is; in the biggest town that is a sixth of the time.
// Those outside the picture ask for no pictures, and get their turn in every 16th of the town's turns, with the time of all of them, as the buildings do (faraway.c).
//
// And in every frame every part of every window, and of every sign over a building, is asked: are you to be seen? Then your picture is
// needed, else it is given back. There are thousands of signs, and nearly all are out of sight. What isn't to be seen is asked in every eighth frame,
// with all that is in it. So a picture is given back a moment later; one that is needed comes at once, as always.
#include "unseen.h"
#include "view.h"
#include "../core/log.h"
#include <stdbool.h>
#include <string.h>

enum { TURNS = 16, ASKED = 8, PLACE = 27, SHOWN = 161 };                      // PLACE: in a person's table of functions; SHOWN: in a part of a window
#define LONGEST 3.0f                             // seconds
static uint32_t g_frame, g_turn;                 // g_turn: one more with every turn of the town
static uint32_t number_of(const void *p) { return (uint32_t)((uintptr_t)p >> 4) * 2654435761u >> 16; }

// ---- people ------------------------------------------------------------------------------------------------------------------
typedef struct { const uintptr_t *functions; } Person;
enum { ROWS = 512, WIDE = 4 };                  // who is in here is looked for in one row of four; when all four are taken, one goes and gets his turn now
static struct { const Person *who[WIDE]; float waited[WIDE]; Stand at[WIDE]; bool seen[WIDE]; } g_people[ROWS];          // at: where he was after his last turn
static void (*g_person)(Person *p, uint32_t seconds);                        // (a float, in an integer's register)
static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
static uint32_t as_bits(float f) { uint32_t bits; memcpy(&bits, &f, sizeof bits); return bits; }

static enum { NOBODY, OUTSIDE, COMES_IN, SEEN } g_now;                        // whose turn it is
bool unseen_needs_no_picture(void) { return g_now == OUTSIDE; }
bool unseen_comes_in(void) { return g_now == COMES_IN; }
static bool g_has;                               // he has a picture
void unseen_has_picture(void) { g_has = true; }

static void person(Person *p, uint32_t seconds) {
    static uint32_t next;
    const uint32_t k = number_of(p), row = k % ROWS;
    float all = as_float(seconds);
    int i = 0;
    while (i < WIDE && g_people[row].who[i] != p) i++;
    if (i < WIDE) {
        all += g_people[row].waited[i];
        if ((k ^ g_turn) % TURNS && all < LONGEST && view_misses(&g_people[row].at[i])) { g_people[row].waited[i] = all; return; }
        g_now = view_misses(&g_people[row].at[i]) ? OUTSIDE : g_people[row].seen[i] ? SEEN : COMES_IN;
    } else { i = (int)(++next % WIDE); g_now = COMES_IN; }
    const bool comes = g_now == COMES_IN, outside = g_now == OUTSIDE;
    g_has = false;
    g_person(p, as_bits(all));
    g_people[row].seen[i] = !outside && (!comes || g_has);                   // (as long as he has none he is coming in)
    g_now = NOBODY;
    float at[3] = { 0 };
    ((void (*)(Person *, float *))p->functions[PLACE])(p, at);
    g_people[row].who[i] = p;
    g_people[row].waited[i] = 0;
    g_people[row].at[i] = (Stand){ at[0], at[2], 0, 0 };
}

// ---- windows and signs ---------------------------------------------------------------------------------------------------------
typedef void (*Ask)(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen);
static Ask g_box, g_button;
static bool can_wait(const void *part, uint32_t seen) { return !(seen && ((const uint8_t *)part)[SHOWN]) && (number_of(part) ^ g_frame) % ASKED; }
static void box(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen) { if (!can_wait(part, seen)) g_box(part, say, matrices, a, b, seen); }
static void button(void *part, void *say, void *matrices, void *a, uint32_t b, uint32_t seen) { if (!can_wait(part, seen)) g_button(part, say, matrices, a, b, seen); }

void unseen_frame(void) { g_frame++; }
void unseen_turn(void) { g_turn++; }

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
