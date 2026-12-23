// One set of corners for all buildings that look the same.
//
// When a building is drawn for the first time the game makes a shape (a BGOGLES2Mesh) with the corners of all the pictures of its animation, 30 KB of
// memory for the graphics and as much in the heap while it is made. Each building gets its own, also when a thousand of the same purple houses stand
// in the town. With a very big town zoomed out there are thousands in the picture, and that is more than a Vita has (see also faraway.c).
//
// The game can do better, and has it switched off: with the setting "EnableVBOCache" of EA's server, buildings with the same animation use the same
// corners (libscorpio 0x1347d5c), counted, while each keeps a small shape of its own. The setting is one byte. Here it is on, and the
// answer of the server, which sets it, no longer matters.
//
// (0.3.3 let the buildings share the whole shape. That was wrong: which picture of the animation is to be seen is written into the shape, and read
// only later, when everything is drawn. So all buildings that shared one showed the picture that the last of them had asked for.)
#include "shapes.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <string.h>

#define SET_SHARING 0x13480ccu                   // (on): stores it
#define ALL_SHARED 0x1a56658u                    // those that are shared, or NULL; at +32 their bytes
static void *const *g_all;

uint32_t shapes_shared_bytes(void) { return g_all && *g_all ? *(const uint32_t *)(const void *)((const char *)*g_all + 32) : 0; }

void shapes_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe59f1008u, 0xe08f1001u, 0xe5c10000u, 0xe12fff1eu }, stay = 0xe12fff1eu /* bx lr */;
    if (!m) return;
    if (memcmp((const void *)(m->base + SET_SHARING), known, sizeof known)) {
        LOGW("patch", "each building keeps corners of its own: the library is not the one it was written for (%#x)", SET_SHARING);
        return;
    }
    ((void (*)(int))(m->base + SET_SHARING))(1);
    plat_code_write((void *)(m->base + SET_SHARING), &stay, sizeof stay);
    plat_flush_code((void *)(m->base + SET_SHARING), sizeof stay);
    g_all = (void *const *)(m->base + ALL_SHARED);
    LOGI("patch", "buildings that look the same share their corners");
}
