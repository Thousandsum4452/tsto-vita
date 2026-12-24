// Who stands behind which building?
//
// What is drawn goes from the back to the front: a list of all buildings in the picture, sorted already, into which the game puts everybody who walks
// about, one after the other. For each it goes through the list from the start and asks every building (and everybody who is in it already) where
// it stands, until it finds the first that this one stands behind. For sixty people between two hundred buildings those are 3500 questions
// in every frame, 4 ms on a Vita.
//
// Here all are asked once, and what they answered stands side by side. Most can be left out by that alone (nobody stands behind a building that begins
// further back), and only at the others the game takes a closer look: how long and wide is it, and does the one belong to it?
#include "crowd.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <arm_neon.h>
#include <stdbool.h>
#include <string.h>

typedef struct Thing Thing;                      // a building, or somebody
typedef struct { float x, y, z; } At;
struct Thing { const uintptr_t *functions; uint32_t a[10]; Thing *next; };
_Static_assert(offsetof(Thing, next) == 44 || sizeof(void *) != 4, "the game's layout");
enum { MOST = 1024, STANDS = 29, ROOM = 4 };       // STANDS: its function that tells where it stands
static struct {
    Thing *it[MOST + ROOM];
    float x[MOST + ROOM], z[MOST + ROOM];
    int n, now;                                  // now: the game takes a closer look at this one
    const Thing *who;                            // the one who is put in; it is in the list itself when the next one comes
    At at;
    bool read;
} g_all;

void crowd_begin(void) { g_all.read = false; g_all.who = NULL; }

static void read_all(Thing *first) {
    g_all.n = 0;
    for (Thing *t = first; t && g_all.n < MOST; t = t->next) {
        At at = { 0, 0, 0 };
        ((void (*)(const Thing *, At *))t->functions[STANDS])(t, &at);
        g_all.it[g_all.n] = t;
        g_all.x[g_all.n] = at.x;
        g_all.z[g_all.n++] = at.z;
    }
    g_all.read = true;
}
static bool put_in(Thing *who) {                 // the one before: where did it go? false: it isn't clear
    if (g_all.n >= MOST) return false;
    int i = g_all.now;
    while (i < g_all.n && g_all.it[i] != who->next) i++;
    if (i > 0 && g_all.it[i - 1]->next != who) return false;
    const size_t after = (size_t)(g_all.n - i);
    memmove(g_all.it + i + 1, g_all.it + i, after * sizeof *g_all.it);
    memmove(g_all.x + i + 1, g_all.x + i, after * sizeof *g_all.x);
    memmove(g_all.z + i + 1, g_all.z + i, after * sizeof *g_all.z);
    g_all.it[i] = who;
    g_all.x[i] = g_all.at.x;
    g_all.z[i] = g_all.at.z;
    g_all.n++;
    return true;
}
// `who` stands at `at`, and the game is about to look at `first`. The one before the next that it has to look at; NULL: look at this one
__attribute__((used)) Thing *crowd_skip(Thing *first, Thing *who, const At *at, Thing *head) {
    if (who != g_all.who) {
        if (!g_all.read || (g_all.who && !put_in((Thing *)(uintptr_t)g_all.who))) read_all(head);
        g_all.who = who;
        g_all.at = *at;
        g_all.now = 0;
    }
    int i = g_all.now;
    while (i < g_all.n && g_all.it[i] != first) i++;
    if (i >= g_all.n) { g_all.now = 0; return NULL; }                         // (more than there is room for)
    const int from = i, last = g_all.n - 1;      // the last one the game always has to see: behind it is the end
    const float32x4_t x = vdupq_n_f32(at->x), z = vdupq_n_f32(at->z);
    for (; i < last; i += 4) {
        const uint32x4_t behind = vandq_u32(vcgeq_f32(x, vld1q_f32(g_all.x + i)), vcleq_f32(z, vld1q_f32(g_all.z + i)));
        const uint64_t which = vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(behind)), 0);
        if (which) { i += __builtin_ctzll(which) / 16; break; }
    }
    if (i > last) i = last;
    g_all.now = i;
    return i > from ? g_all.it[i - 1] : NULL;
}

#define LOOK 0x10074c0u                          // r6: the next to look at, r8: the one before, sl: who, r5: 1 unless its own building is looked for
__attribute__((used)) uintptr_t g_crowd_back;
__attribute__((naked, used, target("arm"))) static void look(void) {
    __asm__(
        "tst r5, #1\n"
        "beq 1f\n"
        "mov r0, r6\n"
        "mov r1, sl\n"
        "sub r2, fp, #128\n"
        "ldr r3, [sp, #44]\n"                    // the land; its list begins at +720
        "ldr r3, [r3, #720]\n"
        "bl crowd_skip\n"
        "cmp r0, #0\n"
        "movne r8, r0\n"
        "ldrne r6, [r0, #44]\n"
        "1: ldr r0, [r6]\n"
        "add r1, sp, #152\n"
        "ldr ip, 2f\n"
        "ldr ip, [ip]\n"
        "bx ip\n"
        "2: .word g_crowd_back\n");
}
void crowd_apply(const SoModule *m) {
    static const uint32_t known[8] = { 0xe5960000u, 0xe28d1098u, 0xe1a09006u, 0xe5902074u, 0xe1a00006u, 0xe12fff32u, 0xe5960000u, 0xe5901058u };
    if (!m) return;
    if (memcmp((const void *)(m->base + LOOK), known, sizeof known)) {
        LOGW("patch", "people are put between the buildings as the game does it: the library is not the one it was written for (%#x)", (unsigned)LOOK);
        return;
    }
    g_crowd_back = m->base + LOOK + 8;
    const uint32_t code[2] = { 0xe51ff004u /* ldr pc, [pc, #-4] */, (uint32_t)(uintptr_t)look };
    plat_code_write((void *)(m->base + LOOK), code, sizeof code);
    plat_flush_code((void *)(m->base + LOOK), sizeof code);
    LOGI("patch", "people find their place between the buildings faster");
}
