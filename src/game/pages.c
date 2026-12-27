// Who gets a place in the pages with the town's pictures.
//
// The town's pictures lie in pages (up to 2048x2048, 8 MB), at least one for each of seven sizes; most buildings are 256x256, 64 to a page. In every frame each
// building that is awake asks for a place for its picture. The nearest to the middle go first, and when all places are taken the others are not
// drawn: a building that isn't there. (EA's servers let phones with much memory have more pages.)
//
// Awake are all in a circle around the screen that is some times as big. In a late town those are 150 different pictures: more than half got no place,
// among them some that should be seen, while others outside the picture had one. While somebody moved over the map each of them was read from
// the card as well. So here
// - those outside the picture come after those in it,
// - and don't ask at all while places are scarce. (They ask in every eighth turn only, so that is found out over some turns: else each
//   throws out the picture of one who is asked for in the next turn, and all are read again and again.)
// - and their pictures are unpacked and wait in memory meanwhile (pictures.c), so they are there in the frame in which they come into the picture. (Up to 0.4.4 they got pages
//   of their own instead, 24 MB in the biggest town, which it then lacked elsewhere.)
// - When those in the picture alone are too many, their size gets one more page, if the graphics have so much to spare.
// And whoever had a place in the frame before keeps it. To find out the game compares each name with all of those: 80,000 times in such a town.
#include "pages.h"
#include "ahead.h"
#include "faraway.h"
#include "pace.h"
#include "pictures.h"
#include "unseen.h"
#include "../android/bionic.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <arm_neon.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { SIZES = 12, SPARE_MB = 14, SPARE_FULL_MB = 26, MOST_PAGES = 3, PATIENCE_MS = 1500, TURNS_OUTSIDE = 8 };                  // SPARE_MB: has to be left when a page more was made (SPARE_FULL_MB: once the game's heap is full as well, and lives on what is left here)
typedef struct { uint32_t a[3]; } Name;
typedef struct { uint8_t a[32]; int wanted; uint8_t b[1552]; const Name *free_name, *free_end; uint8_t b2[40]; int places; uint8_t c[12]; int pages, most; uint8_t d[8]; int w, h, wide, tall; } Pages;     // one size
_Static_assert(offsetof(Pages, wanted) == 32 && offsetof(Pages, free_name) == 1588 && offsetof(Pages, places) == 1636 && offsetof(Pages, pages) == 1652 && offsetof(Pages, most) == 1656 &&
               offsetof(Pages, wide) == 1676, "the game's layout");
static struct {
    const Pages *of;
    int wanted, seen;                            // seen: how many of those in the picture were wanted at once
    int outside_now;                             // of those wanted now, so many are outside the picture
    uint32_t outside[16];                        // and which there were lately: a bit for each, by its name
    unsigned turns;
    uint64_t since;
} g_size[SIZES];
static int g_scarce = -1;                        // this size has too few places, or -1
static uint32_t g_outside[32];                   // which pictures were asked for outside the picture lately while places are scarce, of all sizes
static unsigned g_frames;

static void (*g_ask)(void *pages, const void *name, uint32_t distance, int size, uint32_t a, uint32_t b, uint32_t c);            // (distance: a float in an integer's register)
static void (*g_share_out)(Pages *p);

static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
// One who asks. In the first half of a turn (pace.c) the places of the last one are still in use: then it is only written down, and asks when they have been taken back
typedef struct { void *pages; Name name; uint32_t distance; int size; uint32_t a, b, c; bool outside, later, ahead; } Asks;                  // later: the thread may read it; ahead: it has had no picture yet
static struct { Asks *it; int n, room; } g_written;
static void ask_now(const Asks *q) {
    if (!q->outside) {
        if (q->later) pictures_later(&q->name, as_float(q->distance));
        g_ask(q->pages, &q->name, q->distance, q->size, q->a, q->b, q->c);
        return;
    }
    const uint32_t *n = q->name.a, k = (n[0] * 31 + n[1] * 17 + n[2]) * 2654435761u >> 22;
    g_outside[k / 32] |= 1u << k % 32;
    const float d = as_float(q->distance) + 1e6f;
    if (g_scarce >= 0) {                         // no place yet; but it can wait unpacked, and be there in the frame in which it comes into the picture
        if (q->ahead && !pages_have(q->pages, &q->name)) pictures_read_ahead(q->pages, &q->name, d);
        return;
    }
    if (q->later) pictures_later(&q->name, d);
    uint32_t distance;
    memcpy(&distance, &d, sizeof distance);
    int before[SIZES];
    for (int i = 0; i < SIZES && g_size[i].of; i++) before[i] = g_size[i].of->wanted;
    g_ask(q->pages, &q->name, distance, q->size, q->a, q->b, q->c);
    for (int i = 0; i < SIZES && g_size[i].of; i++) if (g_size[i].of->wanted > before[i]) { g_size[i].outside_now++; g_size[i].outside[k / 32 % 16] |= 1u << k % 32; }
}
static uint32_t g_names_turn;
void pages_ask_now(void) {
    g_names_turn = pace_turn() - 1;              // (what is in the pages is looked at anew)
    for (int i = 0; i < g_written.n; i++) {
        Asks *q = &g_written.it[i];
        q->later |= !pages_have(q->pages, &q->name);                          // (it was thrown out in the meantime)
        ask_now(q);
    }
    g_written.n = 0;
}
static void *g_all_pages;
static void ask(void *pages, const void *name, uint32_t distance, int size, uint32_t a, uint32_t b, uint32_t c) {
    g_all_pages = pages;
    faraway_asks(name, size, a, b, c);
    if (pages_have(pages, name)) { faraway_has_picture(); unseen_has_picture(); }
    Asks q = { .pages = pages, .distance = distance, .size = size, .a = a, .b = b, .c = c, .outside = faraway_turns_outside(), .ahead = faraway_not_seen_yet() };
    if (ahead_moves(name)) pictures_moves(name, !q.ahead && !unseen_comes_in());
    if (q.outside) q.later = q.ahead || ahead_moves(name);
    else {
        if (unseen_needs_no_picture()) return;
        ahead_asks(pages, name);
        q.later = q.ahead || unseen_comes_in();
    }
    memcpy(&q.name, name, sizeof q.name);
    if (pace_early() && g_written.n == g_written.room) {
        const int room = g_written.room ? g_written.room * 2 : 512;
        Asks *more = realloc(g_written.it, (size_t)room * sizeof *more);
        if (more) { g_written.it = more; g_written.room = room; }
    }
    if (pace_early() && g_written.n < g_written.room) g_written.it[g_written.n++] = q;
    else ask_now(&q);
}
void pages_ask(const void *name, uint32_t distance) { if (g_all_pages) ask(g_all_pages, name, distance, 9, 0, 0, 1); }
static int count_bits(uint32_t *bits, int n) {   // and none are left
    int sum = 0;
    for (int i = 0; i < n; i++) { sum += __builtin_popcount(bits[i]); bits[i] = 0; }
    return sum;
}

static void share_out(Pages *p) {                // once a frame for each size: who asked gets a place, as far as there are any
    if (pace_only_draws()) return;
    int i = 0;
    while (i < SIZES - 1 && g_size[i].of && g_size[i].of != p) i++;
    g_size[i].of = p;
    g_size[i].wanted = p->wanted;
    const int room = p->places * p->most;
    if (p->wanted <= room) g_size[i].since = 0;
    else if (!g_size[i].since) g_size[i].since = plat_ms();
    else if (g_scarce >= 0 && p->most > 0 && p->most < MOST_PAGES && plat_ms() - g_size[i].since > PATIENCE_MS && spare_left() >= ((size_t)(heap_is_full() ? SPARE_FULL_MB : SPARE_MB) << 20) + (size_t)p->w * (size_t)p->h * 2) {
        p->most++;
        g_size[i].since = 0;
        LOGI("pages", "%d pictures of %dx%d are to be seen, %d have room: a page more for them (%u MB were free)", p->wanted, p->wide, p->tall, room, (unsigned)(spare_left() >> 20));
    }
    const int seen = p->wanted - g_size[i].outside_now;
    g_size[i].outside_now = 0;
    if (seen > g_size[i].seen) g_size[i].seen = seen;
    bool scarce = p->wanted > room - p->places / 16;
    if (++g_size[i].turns % (2 * TURNS_OUTSIDE) == 0) {
        scarce |= g_size[i].seen + count_bits(g_size[i].outside, 16) > room - p->places / 16;
        g_size[i].seen = 0;
    }
    if (g_scarce < 0 && p->most > 0 && scarce) {
        g_scarce = i;
        g_frames = 0;
        memset(g_outside, 0, sizeof g_outside);
    } else if (g_scarce == i && ++g_frames % (2 * TURNS_OUTSIDE) == 0 && p->wanted + count_bits(g_outside, 32) < room * 7 / 8) g_scarce = -1;     // room for those outside as well by now
    const uint64_t from = plat_us();
    g_share_out(p);
    faraway_took((uint32_t)(plat_us() - from));
}

void pages_tell(char *text, size_t n) {
    size_t at = 0;
    if (n) *text = 0;
    for (int i = 0; i < SIZES && g_size[i].of; i++) {
        const Pages *p = g_size[i].of;
        if (g_size[i].wanted * 2 < p->places * p->most || at + 1 >= n) continue;
        const int k = snprintf(text + at, n - at, "%s%d of %dx%d for %d places", at ? ", " : "", g_size[i].wanted, p->wide, p->tall, p->places * p->most);
        at += k > 0 ? (size_t)k : 0;
    }
}

// Where among these names is this one? `end`: nowhere
static const Name *find_name(const Name *at, const Name *end, const Name *name) {
    const uint32_t a = name->a[0], b = name->a[1], c = name->a[2];
    const uint32x4_t a4 = vdupq_n_u32(a), b4 = vdupq_n_u32(b), c4 = vdupq_n_u32(c);
    for (; end - at >= 4; at += 4) {
        const uint32x4x3_t four = vld3q_u32(at->a);
        const uint32x4_t is_it = vandq_u32(vandq_u32(vceqq_u32(four.val[0], a4), vceqq_u32(four.val[1], b4)), vceqq_u32(four.val[2], c4));
        if (vget_lane_u64(vreinterpret_u64_u16(vmovn_u32(is_it)), 0)) break;
    }
    while (at < end && (at->a[1] != b || at->a[0] != a || at->a[2] != c)) at++;
    return at;
}

// Which names are in them now: two bits for each in a field, so one question is as good as free. One in some thousand that isn't there is taken for one that is
typedef struct { uint8_t a[28]; const Pages *of_size[8]; } AllPages;
enum { FIELD = 1 << 16 };
static uint32_t g_names[FIELD / 32];
static uint32_t bits_of(const Name *n) { return ((n->a[0] * 31 + n->a[1]) * 2654435761u ^ n->a[2]) * 0x85ebca6bu; }
bool pages_have(const void *all, const void *name) {
    if (g_names_turn != pace_turn()) {
        g_names_turn = pace_turn();
        memset(g_names, 0, sizeof g_names);
        for (int i = 0; i < 8; i++) {
            const Pages *p = ((const AllPages *)all)->of_size[i];
            for (const Name *n = p ? p->free_name : NULL; n && n < p->free_end; n++) {
                const uint32_t k = bits_of(n);
                g_names[k % FIELD / 32] |= 1u << k % 32;
                g_names[(k >> 16) / 32] |= 1u << (k >> 16) % 32;
            }
        }
    }
    const uint32_t k = bits_of(name);
    return (g_names[k % FIELD / 32] >> k % 32 & 1) && (g_names[(k >> 16) / 32] >> (k >> 16) % 32 & 1);
}

void pages_got(const void *name) {
    const uint32_t k = bits_of(name);
    g_names[k % FIELD / 32] |= 1u << k % 32;
    g_names[(k >> 16) / 32] |= 1u << (k >> 16) % 32;
}

// The game makes the pages of every size as big as the graphics allow (2048x2048, 8 MB), also for sizes of which few are ever in the picture. It takes the side of
// a page from the graphics' largest size at the moment it makes the size, so that is made smaller for that moment. It then works out the places of a page and, from
// `places`, the most pages; it makes the second one when all places of the first are in use at once.
// Places not in use keep the pictures that were there last. People need that: each step of theirs is a picture, and with 78 places for people instead of
// 1248 three times as many steps had to be read again, in a town nobody touched.
typedef void (*NewSize)(void *all, int wide, int tall, int first, int places, int between, int which, int form, const char *name);
static NewSize g_new_size;
static uintptr_t g_library;
#define LARGEST_GOT 0x1a2d2a8u
static void new_size(void *all, int wide, int tall, int first, int places, int between, int which, int form, const char *name) {
    static const struct { int wide, tall, side, places; } smaller[] = {
        { 38, 84, 1024, 624 },                   // 312 a page, 2 pages of 2 MB
        { 64, 64, 1024, 450 },                   // 225 a page, 2 pages of 2 MB
        { 128, 128, 1024, 196 },                 // 49 a page, 4 pages of 2 MB
        { 256, 512, 1024, 32 },                  // 8 a page, 4 pages of 2 MB
    };
    char *graphics = **(char ***)(g_library + LARGEST_GOT), *can = graphics ? *(char **)(graphics + 72) : NULL;
    int *largest = can ? (int *)(void *)(can + 12) : NULL;
    const int was = largest ? *largest : 0;
    int side = 0;
    for (size_t i = 0; i < sizeof smaller / sizeof *smaller; i++)
        if (smaller[i].wide == wide && smaller[i].tall == tall && was >= 2048) { side = smaller[i].side; places = smaller[i].places; }
    if (side) { *largest = side; LOGI("pages", "pictures of %dx%d get pages of %dx%d", wide, tall, side, side); }
    g_new_size(all, wide, tall, first, places, between, which, form, name);
    if (side) *largest = was;
}
#define NEW_SIZE 0x134bf58u
#define ASK 0x134c07cu
#define FIND 0x1350f84u                          // in the sharing out: a loop from sl to r6 that compares each with r7, the place to r5
#define FOUND 0x1350fb0u
#define SHARE_OUT 0x1350e50u
void pages_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { ASK, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } }, { SHARE_OUT, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd03cu, 0xe59f52c0u } },
        { NEW_SIZE, { 0xe92d48f0u, 0xe28db010u, 0xe24dd010u, 0xe1a07000u } },
        { FIND, { 0x0a000009u, 0xe1a0500au, 0xe1a00005u, 0xe1a01007u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "pictures get their places as the game does it: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_library = m->base;
    g_new_size = (NewSize)so_hook_keep(m->base + NEW_SIZE, (void *)new_size);
    g_ask = (void (*)(void *, const void *, uint32_t, int, uint32_t, uint32_t, uint32_t))so_hook_keep(m->base + ASK, (void *)ask);
    g_share_out = (void (*)(Pages *))so_hook_keep(m->base + SHARE_OUT, (void *)share_out);
    const uint32_t code[8] = { 0xe1a0000au /* mov r0, sl */, 0xe1a01006u /* mov r1, r6 */, 0xe1a02007u /* mov r2, r7 */, 0xe59fc008u /* ldr ip, [pc, #8] */,
                               0xe12fff3cu /* blx ip */, 0xe1a05000u /* mov r5, r0 */, 0xea000000u | (FOUND - (FIND + 24) - 8) >> 2, (uint32_t)(uintptr_t)find_name };
    plat_code_write((void *)(m->base + FIND), code, sizeof code);
    plat_flush_code((void *)(m->base + FIND), sizeof code);
    LOGI("patch", "what is in the picture gets its place first");
}
