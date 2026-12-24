// People move in fewer steps when frames are long.
//
// Somebody who stands about has some thirty pictures, one for each step, 2 KB each and each a file of its own. Fifty people are 1,500 pictures, and there is room for 1,024 of
// that size: whoever comes round again finds his gone, and all are read from the card again and again, 10 to 30 ms in every turn of the
// town. With ten turns a second and fewer most steps aren't seen anyway, but it is always others that are. So when frames are long only every second
// picture is used (or every third, START > Options > Speed): each step is shown a little longer, and all of them have room.
#include "steps.h"
#include "pace.h"
#include "../core/log.h"
#include <string.h>

typedef struct Step Step;
static Step *(*g_step)(void *animation, uint32_t number);
static Step *step(void *animation, uint32_t number) { return g_step(animation, number - number % pace_steps()); }

#define STEP 0x135972cu
void steps_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe92d4c70u, 0xe28db010u, 0xe1a04000u, 0xe5d00016u };
    if (!m) return;
    if (memcmp((const void *)(m->base + STEP), known, sizeof known)) {
        LOGW("patch", "people move in all their steps: the library is not the one it was written for");
        return;
    }
    g_step = (Step *(*)(void *, uint32_t))so_hook_keep(m->base + STEP, (void *)step);
    LOGI("patch", "people move in fewer steps when frames are long");
}
