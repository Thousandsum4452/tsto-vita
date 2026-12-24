// Who has nothing to do.
//
// The button at the upper left shows somebody who has no task. Whenever anybody begins or ends something the game marks its list of them as old, and makes it again
// in the next frame: it goes through all quests and, for each, through everybody who might do it. In a late town with hundreds of people
// somebody always begins something, so it was made in every frame, a tenth of all the work. Twice a second is enough for a button.
#include "idle.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <string.h>

enum { EVERY_MS = 500, IS_OLD = 60 };            // IS_OLD: in the list
static void (*g_make)(uint8_t *list, uint32_t a);
static void (*g_next)(uint8_t *list);            // the button was tapped: somebody else, please
static uint64_t g_made;

static void make(uint8_t *list, uint32_t a) {
    if (list[IS_OLD]) {
        const uint64_t now = plat_ms();
        if (now - g_made < EVERY_MS) return;     // (it stays old)
        g_made = now;
    }
    g_make(list, a);
}
static void next(uint8_t *list) {                // (whoever it is at may be gone: the list has to be right for this)
    if (list[IS_OLD]) g_make(list, 0);
    g_next(list);
}

#define MAKE 0xd89604u
#define NEXT 0xd8b09cu
void idle_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { MAKE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd0ecu, 0xe58d1034u } }, { NEXT, { 0xe92d4c70u, 0xe28db010u, 0xe24dd028u, 0xe1a05000u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "who has nothing to do is found out in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_make = (void (*)(uint8_t *, uint32_t))so_hook_keep(m->base + MAKE, (void *)make);
    g_next = (void (*)(uint8_t *))so_hook_keep(m->base + NEXT, (void *)next);
    LOGI("patch", "who has nothing to do is found out twice a second");
}
