// The buildings that are far from what is on the screen.
//
// In every frame the game goes through all buildings of the town: is it near what is seen? Is it in the picture? Is its job done? Each is a
// kilobyte in another place, and in a town with 7,861 of them that alone takes a Vita 80 ms a frame. A few hundred are near; the others are
// asleep, without a picture. (Near is the game's own word for it: closer to the middle than one corner of the screen is to the other.)
//
// Here the places of all are kept side by side, so it is known at once who is near. Those get their turn in every frame, as always, and so do those
// that have just been. The others get theirs in every 64th, with all the time that has gone by since. And the list of what is drawn is made of
// those in the picture; the game went through all of them, and for every person walked along that list to find his place in it.
// The game's near is a circle seven times as big as the screen, and all in it are awake: they load their pictures, and people who walk where nobody sees
// them read a few hundred small files a second for it. A smaller one is enough (REACH). Of those in it, the ones outside the picture get their turn in
// every eighth frame, and when they are so far out that nothing of them can be in the picture, nobody looks at them in between either.
// (bench/run.sh with CHECK_ORDER=1 lets the game look at all of them after every frame, and compares.)
//
// And those in the picture that stand still. Most buildings and all decorations have an animation of one step: nothing of them can be seen to change, but the game goes through
// all that might have. They have their turn in every fourth one, with the time of all of them, as long as they are in the state they were left in; in between they only
// ask for the place of their picture, as they do in every turn.
//
// And those that come near. Each reads its pictures, and that takes a Vita some ten milliseconds. When the map jumps to a quest, two hundred come near at
// once: a second and more in which nothing moves. So in one turn only as many wake up as go into MOST_MS, those in the picture first.
//
// And their shapes. When a building is drawn for the first time, the game makes a shape of all the pictures of its animation, some 30 KB of graphics
// memory; each building has its own. When it goes to sleep it gives its picture back, but keeps the shape for good. After a walk over the
// biggest town these were 130 MB, more than a Vita has left for them. So when there are many, those far away give theirs back as well, in the
// way the game does it when a building changes its looks. It makes them again when they come into view, as the first time.
#include "faraway.h"
#include "around.h"
#include "crowd.h"
#include "groups.h"
#include "order.h"
#include "pace.h"
#include "pages.h"
#include "shapes.h"
#include "shop.h"
#include "view.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/memory.h"
#include "../platform/platform.h"
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

typedef struct Building Building;
#define FIELD(b, at, type) (*(type *)(void *)((char *)(b) + (at)))
enum { BOX = 224, FLAGS = 280, DISTANCE = 376, ASLEEP = 0x80, DO_TURN = 12, TURNS = 64, SHAPE = 28, IN_PICTURE = 0x1000000, TURNS_NEAR = 8, WHAT = 300, WHAT_KIND = 32, HOLDER = 292, PICTURE = 308, DOES = 392, STEPS = 48, HAS_TO_LOOK = 0x20000000, TURNS_STILL = 4, TURNS_LOOK = 4, STATE = 281, GONE = 52 };
typedef struct { const uintptr_t *functions; void ***blocks; uint32_t room; Places list; uint32_t a[12]; } Sorter;                  // (order.c: Order, from `blocks` on)
typedef struct Person { struct Person *next, *before; const void *who; } Person;                    // std::list
typedef struct { uint32_t a[84]; Person people; uint32_t b[96]; Sorter *all; } Land;                 // (the list's own node has no `who`)
_Static_assert(offsetof(Land, people) == 336 && offsetof(Land, all) == 732, "the game's layout");

// What is known of each, side by side: where it is and how big, in what state it was last seen, and when it had its last turn. And where it is once
// more, as short as it goes, for the one thing that is asked of all of them in every turn
enum { NEAR_ONE = 1, AWAKE = 2, ALWAYS = 4, TO_BE_SEEN = 8, FRESH = 16 };    // ALWAYS: the game counts it as near wherever it stands; FRESH: it has had no picture since it was asleep
typedef struct { int16_t x, z, reach; } Short;                               // reach: the game measures to the nearest corner, that may be so much closer
typedef struct { Short *at; Stand *stand; Building **b; uint32_t *since; uint8_t *state; uintptr_t *kind; uint16_t *album; uint32_t *still; } List;                      // kind: as it was at its last turn
static struct {
    List now, before;                            // (how it was before the list changed)
    int n, room;
    const Land *of;                              // whose; NULL: they have to be read again
    void **begin, **end;
    uint32_t changes;
} g_all;
static struct { void **it, ***blocks; int room; } g_awake;
static uint32_t g_clock, g_step;                 // the town's time, and how much of it went by since the turn before, in microseconds

static void (*g_look)(Building *b);              // how far is it, is it in the picture? Wakes it or lets it sleep
static void (*g_link)(Land *l);                  // makes the list of what is drawn
static const float *(*g_middle)(void);           // of what is seen: x and z
static uint32_t (*g_near_as_is)(void);           // from one corner of the screen to the other, in the town, squared (a float): the game's "near"
static const uint8_t *g_other_measure;           // not 0: the game measures in another way just now

static const uint32_t *g_shapes;                 // what all shapes take together, in bytes: the game counts them itself
static void *(*g_animation)(Building *b);        // its main one, or NULL. In it at SHAPE: the shape, or NULL
static void (*g_give_back)(void *animation);     // the shape

enum { MOST_MS = 60, FEWEST = 4, ANY = 1000 };
static struct { unsigned most, now; uint32_t us; float without, each; bool refused, seen_refused, before; } g_wake = { .most = ANY };        // most: that may wake up in this turn
void faraway_took(uint32_t us) { g_wake.us += us; }

static bool g_fresh, g_has;                      // the building whose turn it is
bool faraway_not_seen_yet(void) { return g_fresh; }
void faraway_has_picture(void) { g_has = true; }
static struct { const Building *of; int times; bool its_own; } g_asked;       // for a picture, in its turn
void faraway_asks(const void *name, int size, uint32_t a, uint32_t b, uint32_t c) {
    if (!g_asked.of) return;
    g_asked.times++;
    g_asked.its_own = size == 9 && !a && !b && c == 1 && !memcmp(name, &FIELD(g_asked.of, PICTURE, uint32_t), 8);          // (the third number is 0 when it asks)
}
static bool g_outside;                           // the building whose turn it is isn't in the picture
bool faraway_turns_outside(void) { return g_outside; }

// Near is up to here: in parts of the way from corner to corner of the screen. From its middle to a corner is half of that
#define REACH 0.7f

static float as_float(uint32_t bits) { float f; memcpy(&f, &bits, sizeof f); return f; }
static uint32_t as_bits(float f) { uint32_t bits; memcpy(&bits, &f, sizeof bits); return bits; }
static void turn(Building *b, uint32_t seconds) { (*(void (***)(Building *, uint32_t))(void *)b)[DO_TURN](b, seconds); }

static uintptr_t kind_of(const Building *b) {
    const char *what = b ? FIELD(b, WHAT, const char *) : NULL;
    return what ? FIELD(what, WHAT_KIND, uintptr_t) : 0;
}
static bool is_same(const Land *l) {
    const Places *p = &l->all->list;
    return g_all.of == l && g_all.begin == p->begin.at && g_all.end == p->end.at && g_all.changes == *order_changes();
}
static bool make_room(List *l, int room) {
    void *at = realloc(l->at, (size_t)room * sizeof *l->at);
    if (at) l->at = at;
    void *stand = realloc(l->stand, (size_t)room * sizeof *l->stand);
    if (stand) l->stand = stand;
    void *b = realloc(l->b, (size_t)room * sizeof *l->b);
    if (b) l->b = b;
    void *since = realloc(l->since, (size_t)room * sizeof *l->since);
    if (since) l->since = since;
    void *state = realloc(l->state, (size_t)room);
    if (state) l->state = state;
    void *kind = realloc(l->kind, (size_t)room * sizeof *l->kind);
    if (kind) l->kind = kind;
    void *album = realloc(l->album, (size_t)room * sizeof *l->album);
    if (album) l->album = album;
    void *still = realloc(l->still, (size_t)room * sizeof *l->still);
    if (still) l->still = still;
    return at && stand && b && since && state && kind && album && still;
}
// Reads the list again. A building that was there before is a few places further on at most; one that isn't found gets its turn at once
static bool read_all(const Land *l) {
    const Places *p = &l->all->list;
    const int n = places_count(p), had = g_all.n;
    if (n > g_all.room) {
        const int room = (n + n / 4 + 7) / 8 * 8;                                // (they are looked at eight at a time)
        if (!make_room(&g_all.now, room) || !make_room(&g_all.before, room)) return false;
        g_all.room = room;
    }
    const List old = g_all.now, now = g_all.before;
    g_all.now = now;
    g_all.before = old;
    void **at = p->begin.at, **last = p->begin.last, ***block = p->begin.block;
    for (int i = 0, k = 0; i < n; i++) {
        int j = k;
        while (j < had && j < k + 64 && old.b[j] != *at) j++;
        now.b[i] = *at;
        if (j < had && j < k + 64) {
            now.at[i] = old.at[j]; now.stand[i] = old.stand[j]; now.since[i] = old.since[j]; now.state[i] = old.state[j]; now.kind[i] = old.kind[j]; now.album[i] = old.album[j]; now.still[i] = old.still[j];
            k = j + 1;
        } else {
            now.at[i] = (Short){ 0, 0, 0 }; now.stand[i] = (Stand){ 0, 0, 0, 0 };
            now.since[i] = g_clock - g_step; now.state[i] = ALWAYS;
            now.kind[i] = kind_of(now.b[i]);
            now.album[i] = 0;
            now.still[i] = 0;
        }
        if (++at == last) { at = *++block; last = at + BLOCK; }
    }
    g_all.n = n;
    g_all.of = l;
    g_all.begin = p->begin.at;
    g_all.end = p->end.at;
    g_all.changes = *order_changes();
    return true;
}

// As the game does it: all from number `i` on
static void all_from(const Land *l, int i, uint32_t seconds) {
    const Places *p = &l->all->list;
    for (; i < places_count(p); i++) {
        const int place = i + (int)(p->begin.at - p->begin.first);
        Building *b = p->begin.block[place / BLOCK][place % BLOCK];
        g_look(b);
        turn(b, seconds);
    }
}

Stand faraway_stand(const void *building) {
    // One that belongs to another has no place of its own: the game goes by the other's. (Up to 0.4.4 it was at 0, 0 here, so 500 in the biggest town had a turn in every one)
    const void *holds = FIELD(building, HOLDER, const void *);
    if (holds) building = holds;
    const float *box = (const float *)(const void *)((const char *)building + BOX);
    return (Stand){ (box[0] + box[3]) * 0.5f, (box[2] + box[5]) * 0.5f, fmaxf(box[3] - box[0], box[5] - box[2]) * 0.5f, box[4] - box[1] };
}

static uint32_t near_for_the_game(void) { return as_bits(as_float(g_near_as_is()) * REACH * REACH); }
static int16_t rounded(float a) { return (int16_t)(a > 32000 ? 32000 : a < -32000 ? -32000 : a); }
static inline float square(float a) { return a * a; }

// In what state it is; 0: it moves. (HAS_TO_LOOK is set for all of them with nearly every event in the town: is it something for you? That can wait for its next turn)
static uint32_t still_as(Building *b) {
    const uint32_t flags = FIELD(b, FLAGS, uint32_t);
    const void *a = flags & ASLEEP ? NULL : g_animation(b);
    typedef struct { uint32_t a; const uint32_t *first, *last; } Steps;
    const Steps *steps = a ? FIELD(a, STEPS, const Steps *) : NULL;
    return steps && steps->last - steps->first == 1 ? ((flags & ~(uint32_t)HAS_TO_LOOK) ^ FIELD(b, DOES, uint32_t) * 2654435761u ^ FIELD(b, GONE, uint8_t)) | 1 : 0;
}

// Its turn. false: buildings came or went
static bool turn_one(const Land *l, int i, bool near, bool other) {
    Building *b = g_all.now.b[i];
    const uint32_t waited = as_bits((float)(g_clock - g_all.now.since[i]) * 1e-6f);
    g_all.now.since[i] = g_clock;
    g_outside = !(FIELD(b, FLAGS, uint32_t) & IN_PICTURE) && !other;
    const bool was_fresh = (g_all.now.state[i] & (AWAKE | ALWAYS)) == 0 || (g_all.now.state[i] & FRESH);
    g_fresh = was_fresh || !(g_all.now.state[i] & (TO_BE_SEEN | ALWAYS));
    g_has = false;
    g_asked.of = b;
    g_asked.times = 0;
    // "Is it something for you?" goes through all that depends on the state of the town, for some buildings 60 things, 5 ms. Something happens all the time in a big one: every fourth turn is enough
    const bool looks_later = (FIELD(b, FLAGS, uint32_t) & HAS_TO_LOOK) && !was_fresh && !other && ((uint32_t)i ^ pace_turn()) % TURNS_LOOK;
    if (looks_later) FIELD(b, FLAGS, uint32_t) &= ~(uint32_t)HAS_TO_LOOK;
    turn(b, waited);
    if (looks_later && is_same(l)) FIELD(b, FLAGS, uint32_t) |= HAS_TO_LOOK;
    g_asked.of = NULL;
    const bool fresh = was_fresh && !g_has;
    g_outside = g_fresh = false;
    if (!is_same(l)) return false;
    const Stand now = faraway_stand(b);
    const float *middle = g_middle(), reach = now.wide * 1.42f + now.high * 2 + 2;
    const float ours = sqrtf(square(middle[0] - now.x) + square(middle[1] - now.z)), games = sqrtf(FIELD(b, DISTANCE, float));
    const uint32_t flags = FIELD(b, FLAGS, uint32_t);
    g_all.now.stand[i] = now;
    g_all.now.still[i] = near && !other && !fresh && g_asked.times == 1 && g_asked.its_own ? still_as(b) : 0;
    g_all.now.kind[i] = kind_of(b);
    if (was_fresh) g_all.now.album[i] = 0;       // (it may look different by now)
    g_all.now.at[i] = (Short){ rounded(now.x), rounded(now.z), rounded(reach) };
    g_all.now.state[i] = (uint8_t)((near ? NEAR_ONE : 0) | (flags & ASLEEP ? 0 : AWAKE) | (flags & IN_PICTURE ? TO_BE_SEEN : 0) |
                                   (!other && fabsf(ours - games) > reach ? ALWAYS : 0) | (fresh ? FRESH : 0));
    if ((flags & ASLEEP) && *g_shapes + shapes_shared_bytes() > (uint32_t)(spare_is_short() ? SHAPES_LEAST_MB : SHAPES_MB) << 20) {
        void *a = g_animation(b);
        if (a && FIELD(a, SHAPE, void *)) g_give_back(a);
    }
    return true;
}

// Which of these eight are near, or were? A bit for each; it may be one too many
static uint32_t some_near(const Short *at, const uint8_t *state, int mx, int mz, int near) {
#ifdef __ARM_NEON
    __builtin_prefetch(at + 64);
    const int16x8x3_t a = vld3q_s16(&at->x);
    const int16x8_t up_to = vqaddq_s16(a.val[2], vdupq_n_s16((int16_t)near)), dx = vabdq_s16(a.val[0], vdupq_n_s16((int16_t)mx)), dz = vabdq_s16(a.val[1], vdupq_n_s16((int16_t)mz));
    const uint8x8_t is = vorr_u8(vmovn_u16(vandq_u16(vcleq_s16(dx, up_to), vcleq_s16(dz, up_to))), vtst_u8(vld1_u8(state), vdup_n_u8(NEAR_ONE | ALWAYS)));
    static const uint8_t bits[8] = { 1, 2, 4, 8, 16, 32, 64, 128 };
    uint8x8_t sum = vand_u8(is, vld1_u8(bits));
    sum = vpadd_u8(sum, sum); sum = vpadd_u8(sum, sum); sum = vpadd_u8(sum, sum);
    return vget_lane_u8(sum, 0);
#else
    uint32_t which = 0;
    for (int i = 0; i < 8; i++)
        if ((state[i] & (NEAR_ONE | ALWAYS)) || (abs(mx - at[i].x) <= near + at[i].reach && abs(mz - at[i].z) <= near + at[i].reach)) which |= 1u << i;
    return which;
#endif
}

// How many may wake up in the next turn? People need new pictures all the time, so what it takes without anybody waking up is known as well
static void count_wakes(void) {
    const float ms = (float)g_wake.us / 1000;
    if (!g_wake.now) g_wake.without += (ms - g_wake.without) / 8;
    else {
        const float each = fmaxf(ms - g_wake.without, 0) / (float)g_wake.now;
        g_wake.each += (each - g_wake.each) / (each > g_wake.each ? 2 : 4);
    }
    const float most = MOST_MS / fmaxf(g_wake.each, 0.05f);
    g_wake.most = most < FEWEST ? FEWEST : most > ANY ? ANY : (unsigned)most;
    g_wake.before = g_wake.seen_refused;
    g_wake.now = g_wake.us = 0;
    g_wake.refused = g_wake.seen_refused = false;
}
static bool may_wake(const Stand *s) {
    const bool seen = !view_misses(s);
    if (g_wake.now < g_wake.most && (seen || !g_wake.before)) { g_wake.now++; return true; }
    g_wake.refused = true;
    g_wake.seen_refused |= seen;
    return false;
}

static void turn_each(Land *l, uint32_t seconds) {
    static uint32_t turns;
    turns++;
    g_step = (uint32_t)(as_float(seconds) * 1e6f + 0.5f);
    g_clock += g_step;
    if (!is_same(l) && !read_all(l)) { all_from(l, 0, seconds); return; }

    count_wakes();
    const bool other = *g_other_measure != 0;
    const float *middle = g_middle();
    const int mx = rounded(middle[0]), mz = rounded(middle[1]), near = rounded(sqrtf(as_float(near_for_the_game()))) + 1;
    for (int from = 0; from < g_all.n; from += 8) {
        // Eight at a time, for nearly all are far away and asleep
        uint32_t which = other ? 0xffu : some_near(&g_all.now.at[from], &g_all.now.state[from], mx, mz, near);
        if (((uint32_t)from ^ turns) % TURNS / 8 == 0) which |= 1u << turns % 8;
        for (; which; which &= which - 1) {
            const int i = from + __builtin_ctz(which);
            if (i >= g_all.n) break;
            const Short at = g_all.now.at[i];
            uint8_t *state = &g_all.now.state[i];
            const int dx = mx - at.x, dz = mz - at.z, up_to = near + at.reach;
            const bool is_near = dx * dx + dz * dz <= up_to * up_to || (*state & ALWAYS) || other;
            if (!is_near && !(*state & NEAR_ONE) && ((uint32_t)i ^ turns) % TURNS) continue;
            // It was near before, and nothing of it is in the picture: now and then is enough
            const bool can_wait = is_near && (*state & (NEAR_ONE | ALWAYS)) == NEAR_ONE && !other && ((uint32_t)i ^ turns) % TURNS_NEAR;
            if (can_wait && !(*state & TO_BE_SEEN) && view_misses(&g_all.now.stand[i])) continue;
            const bool wakes = is_near && !(*state & (NEAR_ONE | ALWAYS)) && !other;
            if (wakes && !may_wake(&g_all.now.stand[i])) continue;
            const uint64_t from_us = wakes ? plat_us() : 0;
            g_look(g_all.now.b[i]);
            if (can_wait && !(FIELD(g_all.now.b[i], FLAGS, uint32_t) & IN_PICTURE)) { *state &= (uint8_t)~TO_BE_SEEN; continue; }
            const uint32_t still = g_all.now.still[i];
            if (still && is_near && !other && ((uint32_t)i ^ turns) % TURNS_STILL) {
                Building *b = g_all.now.b[i];
                if (still_as(b) == still) {
                    g_outside = !(FIELD(b, FLAGS, uint32_t) & IN_PICTURE);
                    const uint32_t *picture = &FIELD(b, PICTURE, uint32_t), name[3] = { picture[0], picture[1], 0 };
                    pages_ask(name, FIELD(b, DISTANCE, uint32_t));
                    g_outside = false;
                    continue;
                }
            }
            if (!turn_one(l, i, is_near, other)) { g_all.of = NULL; all_from(l, i + 1, seconds); return; }
            if (wakes) faraway_took((uint32_t)(plat_us() - from_us));
        }
    }
}

// While the map moves the circle of those near is a little ahead of it: by as much as it moves in AHEAD_S, and so far that what is in the picture stays inside.
// So a building begins to load earlier, and those that come are nearer than those that go. (The middle is the game's own; it gets it back.)
#define AHEAD_S 0.5f
#define HALF_SEEN 0.53f                              // from the middle to a corner, and a little more
void faraway_turn(void *land, uint32_t seconds) {
    Land *l = land;
    static float x, z, fast_x, fast_z;           // where it was, and how fast it moves
    float *middle = (float *)(uintptr_t)g_middle();
    const float was_x = middle[0], was_z = middle[1], s = as_float(seconds), whole = sqrtf(as_float(g_near_as_is()));          // (whole: from corner to corner)
    if (s > 0.001f) {
        const float dx = was_x - x, dz = was_z - z;
        const bool jumps = !(fabsf(dx) + fabsf(dz) < whole / 2);             // to a quest: from there on it stands
        fast_x = jumps ? 0 : fast_x + (dx / s - fast_x) / 2;
        fast_z = jumps ? 0 : fast_z + (dz / s - fast_z) / 2;
        x = was_x;
        z = was_z;
    }
    float ahead_x = fast_x * AHEAD_S, ahead_z = fast_z * AHEAD_S;
    const float far = sqrtf(square(ahead_x) + square(ahead_z)), most = whole * (REACH - HALF_SEEN);
    if (far > most) { ahead_x *= most / far; ahead_z *= most / far; }
    const float to_x = was_x + ahead_x, to_z = was_z + ahead_z;
    middle[0] = to_x;
    middle[1] = to_z;
    if (pace_turn() == 1) {                      // the town has just opened
        order_ready(l->all);
        shop_forget();
    }
    turn_each(l, seconds);
    if (is_same(l)) around_new_turn();
    if (!(middle[0] < to_x || middle[0] > to_x)) middle[0] = was_x;           // (unless somebody moved the map in the meantime)
    if (!(middle[1] < to_z || middle[1] > to_z)) middle[1] = was_z;
}

bool faraway_all(FarawayAll *all) {
    if (!g_all.of) return false;
    const float *middle = g_middle();
    *all = (FarawayAll){ g_all.of, g_all.n, g_all.now.stand, g_all.now.album, middle[0], middle[1], sqrtf(as_float(g_near_as_is())) };
    return true;
}
const void *faraway_picture(int i) { return i >= 0 && i < g_all.n ? &FIELD(g_all.now.b[i], PICTURE, uint32_t) : NULL; }
bool faraway_building(int i, float *x, float *z) {
    if (!g_all.of || i < 0 || i >= g_all.n) return false;
    *x = g_all.now.stand[i].x;
    *z = g_all.now.stand[i].z;
    return true;
}
bool faraway_of_kind(const void *land, uintptr_t kind, void **building) {
    const Land *l = land;
    if (!g_all.of || !is_same(l)) return false;
    *building = NULL;
    for (int i = 0; i < g_all.n; i++) {
        if (g_all.now.kind[i] != kind) continue;
        const Building *b = g_all.now.b[i];
        if (kind_of(b) != kind || (FIELD(b, STATE, uint8_t) & 2) || (FIELD(b, GONE, uint8_t) & 1)) continue;
        *building = g_all.now.b[i];
        break;
    }
    return true;
}

// In a frame in which the town has no turn everybody stands where he stood: the list is the one of the frame before, as long as nobody came or went
static struct { const Land *of; uint32_t people; } g_linked;
static uint32_t people_of(const Land *l) {
    uint32_t sum = 1;
    for (const Person *p = l->people.next; p && p != &l->people; p = p->next) sum = (sum ^ (uint32_t)(uintptr_t)p->who) * 16777619u;
    return sum;
}
static void link_awake(Land *l) {
    static Sorter part;
    int n = 0;
    const uint32_t people = people_of(l);
    if (pace_only_draws() && !pace_had_turn() && is_same(l) && g_linked.of == l && g_linked.people == people) return;
    g_linked.of = NULL;
    crowd_begin();
    if (!is_same(l)) { g_link(l); return; }
    if (g_all.n + BLOCK > g_awake.room) {
        const int room = (g_all.n + 2 * BLOCK) / BLOCK * BLOCK;
        free(g_awake.it); free(g_awake.blocks);
        g_awake.it = malloc((size_t)room * sizeof *g_awake.it);
        g_awake.blocks = malloc((size_t)(room / BLOCK) * sizeof *g_awake.blocks);
        g_awake.room = g_awake.it && g_awake.blocks ? room : 0;
        if (!g_awake.room) { g_link(l); return; }
        for (int i = 0; i < room / BLOCK; i++) g_awake.blocks[i] = g_awake.it + i * BLOCK;
    }
    const bool other = *g_other_measure != 0;
    for (int i = 0; i < g_all.n; i++) if ((g_all.now.state[i] & AWAKE) && (other || (FIELD(g_all.now.b[i], FLAGS, uint32_t) & IN_PICTURE))) g_awake.it[n++] = g_all.now.b[i];
    Sorter *all = l->all;
    part = *all;
    void ***end = &g_awake.blocks[n / BLOCK];
    part.list.begin = (Place){ g_awake.it, g_awake.it, g_awake.it + BLOCK, g_awake.blocks };
    part.list.end = (Place){ g_awake.it + n, *end, *end + BLOCK, end };
    l->all = &part;
    g_link(l);
    l->all = all;
    g_linked.of = l;
    g_linked.people = people;
}

#define LOOP 0x1001a40u                          // in the game's turn of the town: r4 the land, r8 the time, then a loop over all buildings
#define AFTER 0x1001ac4u
#define STOP 0x10020fcu                          // its end
#define LOOK 0x10ad0ccu
#define LINK 0x1005e30u
#define MIDDLE 0x461db8u
#define NEAR 0x461ed4u
#define OTHER_MEASURE 0x1a53410u
#define SHAPES 0x1a5755cu
#define ANIMATION 0x1022c54u
#define GIVE_BACK 0x1349780u
static const struct { uint32_t at, code[6]; } g_places[] = {
    { LOOP, { 0xe59d1008u, 0xe59d0018u, 0xe1500001u, 0x0a00001cu, 0xe5900000u, 0xeb02ad9cu } },
    { STOP, { 0xe24bd028u, 0xecbd8b02u, 0xe28dd004u, 0xe8bd8ff0u, 0xe59d0040u, 0xe2811004u } },
    { LOOK, { 0xe92d48f0u, 0xe28db010u, 0xed2d8b06u, 0xe1a04000u, 0xebced37cu, 0xe1a06000u } },
    { NEAR, { 0xe92d4c10u, 0xe28db008u, 0xe59f4038u, 0xe08f4004u, 0xed940a00u, 0xeeb50a40u } },
    { LINK, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b10u, 0xe24dd0d0u, 0xe59012dcu } },
    { ANIMATION, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe5900000u, 0xe5901058u, 0xe1a00004u } },
    { GIVE_BACK, { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe5900000u, 0xe3a01002u, 0xe5902034u } },
};
uintptr_t g_town_goes_on, g_town_stops;           // read by patches.S
extern void town_buildings(void);
// ---- which ones are in this part of the town? ------------------------------------------------------------------------------------
// With every step of the finger that draws an area, the game asks each building of the town for its corners, 8,700 times something that lies far off in memory. Where they stand is here,
// side by side. Those that stand well away from the area are left out, and the game looks at the rest itself: it is given a list with only them.
enum { A_BLOCK = 64, SOME_BLOCKS = 32, FIRST_OF = 9, END_OF = 10 };         // FIRST_OF, END_OF: functions of the list, where it begins and ends
#define WELL_AWAY 1500.0f                        // more than twice as long as the longest building
typedef struct { Building **at, **first, **last, ***block; } Where;
static struct { Building *b[SOME_BLOCKS * A_BLOCK + 1], **block[SOME_BLOCKS + 1]; int n; } g_some;
static Where some(int i) { Building ***block = &g_some.block[i / A_BLOCK]; return (Where){ *block + i % A_BLOCK, *block, *block + A_BLOCK, block }; }
static void some_first(Where *out, const void *list) { (void)list; *out = some(0); }
static void some_end(Where *out, const void *list) { (void)list; *out = some(g_some.n); }
static int (*g_inside)(const Land *l, const float *box, void *out);
static int inside(const Land *l, const float *box, void *out) {              // box: x, y, z from, and to
    static const uintptr_t *functions[1];
    static uintptr_t table[END_OF + 1];
    static Land only;
    if (!is_same(l)) return g_inside(l, box, out);
    const float x = fminf(box[0], box[3]) - WELL_AWAY, x2 = fmaxf(box[0], box[3]) + WELL_AWAY, z = fminf(box[2], box[5]) - WELL_AWAY, z2 = fmaxf(box[2], box[5]) + WELL_AWAY;
    g_some.n = 0;
    for (int i = 0; i < g_all.n; i++) {
        const Stand *s = &g_all.now.stand[i];
        if (s->x < x || s->x > x2 || s->z < z || s->z > z2) continue;
        if (g_some.n == SOME_BLOCKS * A_BLOCK) return g_inside(l, box, out);
        g_some.b[g_some.n++] = g_all.now.b[i];
    }
    for (int i = 0; i <= SOME_BLOCKS; i++) g_some.block[i] = g_some.b + i * A_BLOCK;
    table[FIRST_OF] = (uintptr_t)some_first;
    table[END_OF] = (uintptr_t)some_end;
    functions[0] = table;
    only.all = (Sorter *)(void *)functions;
    return g_inside(&only, box, out);
}

#define IN_AN_AREA 0xffea10u
void faraway_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "all buildings get their turn in every frame: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    g_look = (void (*)(Building *))(m->base + LOOK);
    g_middle = (const float *(*)(void))(m->base + MIDDLE);
    g_other_measure = (const uint8_t *)(m->base + OTHER_MEASURE);
    g_shapes = (const uint32_t *)(m->base + SHAPES);
    g_animation = (void *(*)(Building *))(m->base + ANIMATION);
    g_give_back = (void (*)(void *))(m->base + GIVE_BACK);
    g_near_as_is = (uint32_t (*)(void))so_hook_keep(m->base + NEAR, (void *)near_for_the_game);
    if (!g_near_as_is) return;
    g_link = (void (*)(Land *))so_hook_keep(m->base + LINK, (void *)link_awake);
    if (!g_link) return;
    g_town_goes_on = m->base + AFTER;
    g_town_stops = m->base + STOP;
    so_hook_arm(m->base + LOOP, (void *)town_buildings);
    static const uint32_t code[4] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd02cu, 0xe1a0a001u };
    if (!memcmp((const void *)(m->base + IN_AN_AREA), code, sizeof code)) g_inside = (int (*)(const Land *, const float *, void *))so_hook_keep(m->base + IN_AN_AREA, (void *)inside);
    pace_can_halve();
    LOGI("patch", "buildings far away get their turn now and then");
}
