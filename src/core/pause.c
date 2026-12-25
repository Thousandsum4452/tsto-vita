// See pause.h. The stack holds, for each function that is under way, where the one that called it goes on: an address right behind a call. From the outside
// inwards the next such address is taken that fits: when the call names its function, the address lies in that one. The game goes on meanwhile and what
// has ended stays on the stack for a while, so the innermost ones may be of a call that is over; what several lines have in common is right.
#include "pause.h"
#include "log.h"
#include "../loader/so_loader.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { FIRST = 2048, DEEP = 4096, CHAIN = 20, LINES = 300, LONGEST = 0x8000 };         // in words: how far down the outermost may be, and any next one; bytes of a function

static volatile uintptr_t g_from, g_lowest;              // where the game's functions begin on the stack, and how far down it goes (asked for once: the Vita
                                                         // says of no address of a stack that there is memory, so 0.4.0 to 0.4.3 found nothing there)
void __attribute__((noinline)) pause_mark(void) {
    volatile uint32_t below[FIRST];                                          // what earlier calls have left there would be taken for the outermost
    for (int i = 0; i < FIRST; i++) below[i] = 0;
    if (!g_lowest) g_lowest = plat_stack_start();
    g_from = (uintptr_t)(below + FIRST);
}

static uint32_t word(uint32_t a) { return *(const uint32_t *)(uintptr_t)a; }

// The library a function goes on in at a, right behind a call (there is data between the functions too)
static const SoModule *back_at(uint32_t a) {
    const SoModule *m = (a & 3) ? NULL : so_module_at(a);
    if (!m || a - m->base < 4 || a - m->base >= m->code_size) return NULL;
    const uint32_t call = word(a - 4);
    return (call & 0x0f000000u) == 0x0b000000u /* bl */ || (call & 0x0ffffff0u) == 0x012fff30u /* blx r */ ? m : NULL;
}
// Can the function that was called right before `back` be the one `inner` is in?
static bool fits(uint32_t back, uint32_t inner) {
    const uint32_t call = word(back - 4);
    if ((call & 0x0f000000u) != 0x0b000000u) return true;                    // by a pointer: anyone
    const uint32_t to = back + 4 + (uint32_t)((int32_t)(call << 8) >> 6);
    if (!so_module_at(to)) return false;
    if ((word(to) & 0xffffff00u) == 0xe28fc600u) return true;                // by the table of names: the same
    return inner > to && inner - to < LONGEST;
}

int pause_chain(uint32_t *out, int most) {
    const volatile uint32_t *at = (const volatile uint32_t *)(g_from & ~(uintptr_t)3);                // (the other thread goes on writing there: each word is read once)
    if (!at || !g_lowest) return 0;
    uint32_t back = 0;
    int n = 0;
    while (n < most) {
        const int far = n ? DEEP : FIRST;
        int i = 1, other = 0;
        uint32_t found = 0;
        const SoModule *m = NULL;
        for (; i < far; i++) {
            const uint32_t a = (uint32_t)(uintptr_t)(at - i);
            if (a < g_lowest) break;                                         // the end of the stack
            found = at[-i];
            if (!(m = back_at(found))) continue;
            if (!n || fits(back, found)) break;
            if (!other) other = i;
        }
        // None fits when a function ends by jumping to another one, as the one does that gives each state of the game its turn: then the next one there is
        // (Up to 0.4.5 every pause in the town ended there: "1100410")
        if (i == far || !m) {
            if (!other) break;
            i = other;
            found = at[-i];
            m = back_at(found);
            if (!m) break;
        }
        at -= i;
        back = found;
        out[n++] = back - (uint32_t)m->base;
    }
    return n;
}

void pause_tell(unsigned busy_ms) {
    static int lines;
    if (lines >= LINES) return;
    uint32_t chain[CHAIN];
    const int n = pause_chain(chain, CHAIN);
    char s[CHAIN * 9 + 1] = "";
    for (int i = 0, k = 0; i < n; i++) k += snprintf(s + k, sizeof s - (size_t)k, " %x", (unsigned)chain[i]);
    static char before[sizeof s];
    if (!strcmp(s, before)) return;              // still there
    memcpy(before, s, sizeof s);
    lines++;
    LOGI("pause", "after %u ms the game is in%s", busy_ms, n ? s : " none of its functions that could be found");
}
