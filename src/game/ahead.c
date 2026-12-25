// The next picture of whoever moves is read before it is needed.
//
// Everything that moves in the town is a row of pictures, one for each step, and each is a file of its own: 2 KB for a person. Where many people are new, the frame
// read 20 to 50 of them from the card one after the other, 100 to 170 ms, again in the next frame, and so on for ten seconds: every time the map
// was moved to another part of a big town.
//
// So when somebody makes a step, a thread reads the picture of the next one (pictures.c). And when it isn't there in time the step waits, not
// the frame: he keeps the picture he has for a moment longer, and his clock stands still for as long.
#include "ahead.h"
#include "pace.h"
#include "pages.h"
#include "pictures.h"
#include "../core/log.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct { uint32_t a[3]; } Name;
typedef struct { uint32_t a; Name name; float lasts; uint32_t b[3]; } Step;
typedef struct { uint32_t a; const Step *step; uint32_t b[3]; uint16_t steps; uint8_t flags; } Animation;
enum { IS_LOADED = 4, IN_ONE_FILE = 1 };         // flags
typedef struct { const Animation *animation; void *a; Name name; uint32_t b[9]; const Step *step; uint32_t c; float time, until; uint32_t number; bool stopped, again; } Player;        // one that moves
_Static_assert((sizeof(Step) == 32 && offsetof(Animation, steps) == 20 && offsetof(Animation, flags) == 22 && offsetof(Player, name) == 8 && offsetof(Player, step) == 56 &&
                offsetof(Player, time) == 64 && offsetof(Player, number) == 72 && offsetof(Player, again) == 77) || sizeof(void *) != 4, "the game's layout");

static void (*g_play)(Player *p, uint32_t seconds, uint32_t again);           // (seconds: a float in an integer's register)
static Player *g_player, g_before;               // whose turn it is, and how he was before it
static const void *g_pages;                      // where he asked for his picture; NULL: he didn't

static bool is_same(const Name *a, const Name *b) { return !memcmp(a, b, sizeof *a); }
bool ahead_moves(const void *name) { return g_player && name == &g_player->name; }

void ahead_asks(const void *all_pages, const void *name) {
    if (!ahead_moves(name)) return;
    Player *p = g_player;
    g_pages = all_pages;
    if (!g_before.step || g_before.animation != p->animation || is_same(&g_before.name, &p->name) || (p->animation->flags & IN_ONE_FILE)) return;
    if (pages_have(all_pages, &p->name) || !pages_have(all_pages, &g_before.name) || pictures_read_ahead(all_pages, &p->name, NEXT_STEP)) return;
    p->name = g_before.name;
    p->step = g_before.step;
    p->time = g_before.time;
    p->until = g_before.until;
    p->number = g_before.number;
}

static void play(Player *p, uint32_t seconds, uint32_t again) {
    g_before = *p;
    g_player = p;
    g_pages = NULL;
    g_play(p, seconds, again);
    g_player = NULL;
    const Animation *a = p->animation;
    if (!g_pages || !p->step || is_same(&g_before.name, &p->name) || !a || !(a->flags & IS_LOADED) || (a->flags & IN_ONE_FILE)) return;
    uint32_t next = p->number + pace_steps() - p->number % pace_steps();
    if (next >= a->steps) next = 0;
    const Name *name = &a->step[next].name;
    if (is_same(name, &p->name) || (!next && !p->again) || pages_have(g_pages, name)) return;
    pictures_read_ahead(g_pages, name, NEXT_STEP);
}

#define PLAY 0x1361a98u
void ahead_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe1a04000u };
    if (!m) return;
    if (memcmp((const void *)(m->base + PLAY), known, sizeof known)) {
        LOGW("patch", "the pictures of people are read in the frame: the library is not the one it was written for");
        return;
    }
    g_play = (void (*)(Player *, uint32_t, uint32_t))so_hook_keep(m->base + PLAY, (void *)play);
    LOGI("patch", "the next picture of whoever moves is read ahead");
}
