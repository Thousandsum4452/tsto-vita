// How big the game's windows and buttons are.
//
// Until 0.4.3 the game was told of a smaller screen, and its picture was made larger: everything had to be made anew for that. But the game can do it by itself,
// though it never does: the one who keeps its windows has a number for how large a window's measure is, 1 all the time. A window that opens is laid out
// for a screen of that part of the real one, and then drawn so much larger. So with 0.75 the buttons are a third bigger, still at the edges, and drawn in all the
// pixels the Vita has. The town isn't a window: it stays as it is.
// It counts when a window opens. So the buttons around the town are put away and shown again, as the game does it when moving buildings begins and ends;
// any other window has the new size when it opens the next time.
#include "size.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#define WINDOWS 0x1a459f4u                       // who keeps the windows: they are at 68 by their numbers, the measure at 740
#define HUD 0x1a53d20u                           // who keeps the buttons around the town
#define PUT_AWAY 0x11358e0u                      // void (hud)
#define SHOW 0x1132608u                          // void (hud)
#define OPEN_WINDOW 0x117bf00u                   // (keeper, window, ?, its number, ...)
#define MEASURE_OF 0x117c3bcu                    // float (keeper, its number)
#define NEW_KEEPER 0x117aef8u                    // the first of them: here the measure is set
enum { WINDOW = 68, OPEN = 105, MEASURE = 740, OURS = 2, FRIENDS = 4, TICKET = 49 };      // OURS, FRIENDS: the buttons around the town at home, and at a friend's

static const float g_factor[SIZES] = { 1, 1.17f, 4 / 3.0f, 1.5f, 1.7f };
static uintptr_t g_base;
static int g_want;

int size_chosen(void) {
    static const int8_t before[] = { 0, 2, 3 };  // (until 0.4.3 there were three, under another name)
    const int old = settings_number("buttons", 1), n = settings_number("button-size", before[old < 0 || old > 2 ? 1 : old]);
    return n < 0 || n >= SIZES ? 2 : n;
}
void size_choose(int size) { settings_set_number("button-size", size); }

float size_factor(int size) { return g_factor[size < 0 || size >= SIZES ? 0 : size]; }
static float *measure(void) {                    // NULL: there are no windows yet
    char *keeper = g_base ? *(char **)(g_base + WINDOWS) : NULL;
    return keeper ? (float *)(void *)(keeper + MEASURE) : NULL;
}
static int which(float m) {
    int best = 0;
    for (int i = 1; i < SIZES; i++) {
        const float off = m * g_factor[i] - 1, than = m * g_factor[best] - 1;
        if ((off < 0 ? -off : off) < (than < 0 ? -than : than)) best = i;
    }
    return best;
}
int size_now(void) { const float *m = measure(); return m ? which(*m) : -1; }
float size_here(void) { const float *m = measure(); return m && *m > 0.1f ? 1 / *m : 1; }
void size_want(int size) { g_want = size < 0 || size >= SIZES ? 0 : size; }

static bool is_open(int window) {
    const char *w = *(char **)(*(char **)(g_base + WINDOWS) + WINDOW + 4 * window);
    return w && w[OPEN];
}
void size_frame(void) {
    float *m = measure();
    if (!m || which(*m) == g_want) return;
    *m = 1 / g_factor[g_want];
    void *hud = *(void **)(g_base + HUD);
    const bool shown = hud && (is_open(OURS) || is_open(FRIENDS));
    if (shown) {
        ((void (*)(void *))(g_base + PUT_AWAY))(hud);
        ((void (*)(void *))(g_base + SHOW))(hud);
    }
    LOGI("size", "the game's buttons are %d %% as big now%s", (int)(g_factor[g_want] * 100 + 0.5f), shown ? "" : ", when they are shown next");
}

// The scratch ticket's window always has the usual size. What is scratched away is a picture of its own there, which doesn't know of the window's measure: in a larger window it
// covered only a part of the ticket, beside its place, and was touched somewhere else than it was seen. (0.4.4 and 0.4.5)
//
// But the ticket in it is twice as big as on a phone, as far as there is room above the list of prizes, and in the middle. The game can do that by itself: on a screen on which the
// ticket is too high it makes it smaller, with all that is on it, with the picture that is scratched away and where that is touched. So it is told here that this is such a screen,
// and gets another height for the ticket.
#define TICKET_FITS 0x5be008u                    // is there room above the prizes for a ticket of the usual height?
#define TICKET_TOP 0x5be1f4u                     // so far from the upper edge, a float
enum { TIMES = 2, TOP = 32, BELOW = 6, GET_Y = 10 };
static int ticket_height(void *prizes, int usual) {
    const int room = (*(int (***)(void *))prizes)[GET_Y](prizes) - TOP - BELOW;
    return usual * TIMES < room ? usual * TIMES : room > 0 ? room : usual;
}
static void bigger_ticket(uintptr_t base) {
    static const uint32_t was[7] = { 0xe5901000u, 0xe5911028u, 0xe12fff31u, 0xe1a05000u, 0xe59d0040u, 0xe1550000u, 0xaa0000d6u }, top_was = 0xe3a02000u;
    const uint32_t code[7] = { 0xe59d1040u /* ldr r1, [sp, #64] */, 0xe59fc008u /* ldr ip, [pc, #8] */, 0xe12fff3cu /* blx ip */, 0xe1a05000u /* mov r5, r0 */, 0xea000001u /* b, to what comes after */,
                               (uint32_t)(uintptr_t)ticket_height, 0 }, top = 0xe3a02442u /* mov r2, #32.0f */;
    if (memcmp((const void *)(base + TICKET_FITS), was, sizeof was) || memcmp((const void *)(base + TICKET_TOP), &top_was, 4)) {
        LOGW("patch", "the scratch ticket keeps its size: the library is not the one it was written for");
        return;
    }
    plat_code_write((void *)(base + TICKET_FITS), code, sizeof code);
    plat_flush_code((void *)(base + TICKET_FITS), sizeof code);
    plat_code_write((void *)(base + TICKET_TOP), &top, sizeof top);
    plat_flush_code((void *)(base + TICKET_TOP), sizeof top);
}
static void *(*g_open)(char *keeper, void *window, uint32_t a, int number, uint32_t b, uint32_t c, uint32_t d, uint32_t e);
static float (*g_measure_of)(char *keeper, int number);
static bool stays(int number) { return number == TICKET; }
static void *open_window(char *keeper, void *window, uint32_t a, int number, uint32_t b, uint32_t c, uint32_t d, uint32_t e) {
    float *m = (float *)(void *)(keeper + MEASURE);
    const float before = *m;
    if (stays(number)) *m = 1;
    void *r = g_open(keeper, window, a, number, b, c, d, e);
    *m = before;
    return r;
}
static __attribute__((pcs("aapcs"))) float measure_of(char *keeper, int number) {
    const float all = *(float *)(void *)(keeper + MEASURE), its = ((__attribute__((pcs("aapcs"))) float (*)(char *, int))(void *)g_measure_of)(keeper, number);
    return stays(number) && all > 0.1f ? its / all : its;
}

void size_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { OPEN_WINDOW, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b04u } }, { MEASURE_OF, { 0xe92d4800u, 0xe1a0b00du, 0xe590300cu, 0xe280c004u } },
        { PUT_AWAY, { 0xe92d4c70u, 0xe28db010u, 0xe1a04000u, 0xe5900020u } }, { SHOW, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b04u } },
        { NEW_KEEPER, { 0xe92d4830u, 0xe28db008u, 0xed2d8b04u, 0xf2808050u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "the game's buttons keep their size: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_base = m->base;
    g_open = (void *(*)(char *, void *, uint32_t, int, uint32_t, uint32_t, uint32_t, uint32_t))so_hook_keep(m->base + OPEN_WINDOW, (void *)open_window);
    bigger_ticket(m->base);
    g_measure_of = (float (*)(char *, int))so_hook_keep(m->base + MEASURE_OF, (void *)measure_of);
}
