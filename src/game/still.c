// The town isn't drawn anew when only the map has moved.
//
// When frames are long the town has its turn in every second or third one only (pace.c), and in the others nothing in it moves. The game draws all of
// it all the same: it looks for the place of each building, person and piece of ground, sorts them and hands them over one by one. On a Vita that is most of
// such a frame. But the graphics still have the corners of the frame before, and the map is looked at from the same side always: moving it or going
// nearer is the same picture somewhere else and in another size. So these corners are drawn once more, with that as their matrix.
//
// The game collects what is to be drawn in queues, one for each thing that is looked at in its own way: the town, the signs above it, windows and buttons.
// Only the town's is left empty; the others are filled and drawn as always, after it. What lay just outside the picture is kept as well (batch.c, EDGE),
// so there is something at the sides when the map moves. When it moves further than that, the town is drawn anew.
#include "still.h"
#include "order.h"
#include "pace.h"
#include "../core/log.h"
#include "../gfx/batch.h"
#include <math.h>
#include <stddef.h>
#include <string.h>

typedef struct { const uintptr_t *functions; float seen[16], from[16]; } Queue;                       // row after row. Where something is in the picture: seen * from * its place
typedef struct { uint8_t a[160]; Queue *open; const uint8_t *camera; } View;
typedef struct { uint8_t a[120]; View *view; void *land; } Town;
typedef struct { Queue *queue[10]; uint32_t n; } Queues;
_Static_assert((offsetof(Town, view) == 120 && offsetof(View, open) == 160 && offsetof(Queues, n) == 40) || sizeof(void *) != 4, "the game's layout");
enum { SEEN = 328, FROM = 68, FLUSH = 3 };       // in a camera; a queue's function that draws all that is in it

static void (*g_ground)(Town *t), (*g_rest)(Town *t);                        // the game's: the first and the second half of what is in the town's queue
static void (*g_open)(View *v), (*g_close)(View *v);
static const Queue *g_queue;                     // the town's, of this frame
static struct { const Town *town; const void *land; float at[16]; uint32_t order; bool right; } g_kept;                 // what was drawn: whose, and from where
static float g_to[16];                           // from there to here
static bool g_again, g_used, g_changed;
static StillCount g_count;

void still_not(void) { g_changed = true; }
bool still_was_used(void) { return g_used; }
StillCount still_count(void) {
    StillCount c = g_count;
    if (!c.why) c.why = "";
    memset(&g_count, 0, sizeof g_count);
    return c;
}

static void both(float *out, const float *a, const float *b) {
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) out[i * 4 + k] = a[i * 4] * b[k] + a[i * 4 + 1] * b[4 + k] + a[i * 4 + 2] * b[8 + k] + a[i * 4 + 3] * b[12 + k];
}
static bool is_flat(const float *m) { return m[12] == 0 && m[13] == 0 && m[14] == 0 && m[15] == 1; }      // nothing gets smaller with the distance
// What brings a place in the old picture to where it is in the new one: now * (old backwards)
static bool from_old_to_new(float *out, const float *now, const float *old) {
    if (!is_flat(now) || !is_flat(old)) return false;
    const float a = old[0], b = old[1], c = old[2], d = old[4], e = old[5], f = old[6], g = old[8], h = old[9], i = old[10];
    const float all = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(fabsf(all) > 1e-30f)) return false;
    float back[16] = { (e * i - f * h) / all, (c * h - b * i) / all, (b * f - c * e) / all, 0, (f * g - d * i) / all, (a * i - c * g) / all, (c * d - a * f) / all, 0,
                       (d * h - e * g) / all, (b * g - a * h) / all, (a * e - b * d) / all, 0, 0, 0, 0, 1 };
    for (int r = 0; r < 3; r++) back[r * 4 + 3] = -(back[r * 4] * old[3] + back[r * 4 + 1] * old[7] + back[r * 4 + 2] * old[11]);
    both(out, now, back);
    return true;
}
#define FAR 1.1f                                 // (what was kept goes to BATCH_EDGE, but of the ground there is less beside the picture)
_Static_assert(FAR < BATCH_EDGE, "more than there is");
// Is all of the new picture inside what was kept? (Only moved, nearer or further away: the same everywhere)
static bool reaches(const float *to) {
    if (fabsf(to[1]) + fabsf(to[4]) + fabsf(to[2]) + fabsf(to[6]) > 1e-3f || !(to[0] > 0.5f && to[5] > 0.5f && to[0] < 2 && to[5] < 2)) return false;
    return to[0] * FAR - fabsf(to[3]) >= 1 && to[5] * FAR - fabsf(to[7]) >= 1;
}

static bool can_be_shown_again(const Town *t) {
    if (!pace_only_draws() || !g_kept.town) return false;
    if (g_changed || g_kept.town != t || g_kept.land != t->land || g_kept.order != *order_changes()) { g_count.changed++; return false; }
    if (!g_kept.right || !batch_is_kept()) { g_count.not_kept++; if (batch_why_not_kept()) g_count.why = batch_why_not_kept(); return false; }
    float now[16], seen[16], from[16];
    memcpy(seen, t->view->camera + SEEN, sizeof seen);
    memcpy(from, t->view->camera + FROM, sizeof from);
    both(now, seen, from);
    if (from_old_to_new(g_to, now, g_kept.at) && reaches(g_to)) return true;
    g_count.moved++;
    return false;
}
static void ground(Town *t) {
    g_used = g_again = t->view && t->view->camera && can_be_shown_again(t);
    if (!g_again) { g_ground(t); return; }
    g_open(t->view);
}
static void rest(Town *t) {
    if (t->view) g_queue = t->view->open;
    if (g_again) { g_close(t->view); g_count.used++; }
    else {
        g_kept.town = t;
        g_kept.land = t->land;
        g_changed = false;
        g_rest(t);
    }
}
// Every piece of a window or a sign is five things that lie anywhere in the memory. The game follows them one after the other and waits for each; the processor can fetch several at once
// when it is told in time. (150 pieces in the town's buttons and signs: a millisecond and a half of waiting, in every frame)
static void fetch_ahead(const Queue *q) {
    typedef struct { uint8_t a[20]; const void *look; const void *users; uint8_t b[60]; const void *corners, *order; } Mesh;
    typedef struct { uint8_t a[72]; const Mesh *mesh; } Piece;
    _Static_assert((offsetof(Mesh, corners) == 88 && offsetof(Mesh, order) == 92) || sizeof(void *) != 4, "the game's layout");
    const Piece *const *first, *const *last;
    memcpy(&first, (const char *)q + 132, sizeof first);
    memcpy(&last, (const char *)q + 136, sizeof last);
    enum { AT_ONCE = 48 };                       // (they have to stay in the cache until they are used)
    const Piece *const *end = last - first > AT_ONCE * 4 ? first + AT_ONCE * 4 : last;
    for (const Piece *const *p = first; p < end; p++) { __builtin_prefetch(*p); __builtin_prefetch((const char *)*p + 64); }
    for (const Piece *const *p = first; p < end; p++) for (int k = 0; k < 128; k += 32) __builtin_prefetch((const char *)(*p)->mesh + k);
    for (const Piece *const *p = first; p < end; p++) { const Mesh *m = (*p)->mesh; __builtin_prefetch(m->corners); __builtin_prefetch((const char *)m->corners + 32); __builtin_prefetch(m->order); __builtin_prefetch(m->look); }
}
static void all_queues(Queues *q) {
    for (uint32_t i = 0; i < q->n; i++) {
        Queue *one = q->queue[i];
        void (*const flush)(Queue *) = (void (*)(Queue *))one->functions[FLUSH];
        if (one != g_queue) { fetch_ahead(one); flush(one); continue; }
        if (g_again) {
            flush(one);                          // (it is empty; but it makes ready what the game expects)
            batch_show_again(g_to);
        } else {
            both(g_kept.at, one->seen, one->from);
            g_kept.right = is_flat(g_kept.at);
            g_kept.order = *order_changes();
            batch_keep(true);
            flush(one);
            batch_keep(false);
        }
        g_queue = NULL;
    }
}

#define GROUND 0xf08860u
#define REST 0xf09234u
#define ALL_QUEUES 0x1355d70u
#define OPEN 0x135ea64u
#define CLOSE 0x135ec98u
void still_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { GROUND, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b06u } }, { REST, { 0xe92d4830u, 0xe28db008u, 0xe1a04000u, 0xeb088599u } },
        { ALL_QUEUES, { 0xe92d4830u, 0xe28db008u, 0xe1a04000u, 0xe5900028u } }, { OPEN, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe59f00e8u } }, { CLOSE, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe59f0038u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "the town is drawn anew in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_open = (void (*)(View *))(m->base + OPEN);
    g_close = (void (*)(View *))(m->base + CLOSE);
    g_ground = (void (*)(Town *))so_hook_keep(m->base + GROUND, (void *)ground);
    g_rest = (void (*)(Town *))so_hook_keep(m->base + REST, (void *)rest);
    so_hook_arm(m->base + ALL_QUEUES, (void *)all_queues);
    LOGI("patch", "the town isn't drawn anew when only the map has moved");
}
