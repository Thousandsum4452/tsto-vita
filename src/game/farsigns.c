// The signs over buildings that aren't on the screen.
//
// In a big town there is money over 1,400 buildings. In every frame the game moves each of these signs to where its building is on the screen, asks
// for its picture, and gives it to the sign, wherever that is: a fifth of a frame. Here those that can't be on the screen are hidden, the way
// the game hides the sign of somebody who is indoors, and only every 16th frame looks where they are; and the pictures of hidden signs are left out.
//
// The game keeps the signs in a tree, and their pictures in another, and goes through both from leaf to leaf, several times in a frame. Here what is in a
// tree is written down once in a row (Row), and again when something was put into the tree or taken out.
#include "farsigns.h"
#include "faraway.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

enum { OWNER = 252, STATE = 292, STAYS = 1, IS_BUILDING = 22, PLACE = 27, ASKED = 16 };                    // STAYS: it isn't flying to its place any more
typedef struct { const uintptr_t *functions; } Owner;                        // a building or somebody; the two numbers are places in its table of functions
// Who is in here is looked for in one row of four. When all four are taken, one of them has to go: then that sign is moved once more, no harm done
enum { ROWS = 2048, WIDE = 4 };
typedef struct { uintptr_t who[ROWS][WIDE]; } Known;
static Known g_hidden, g_quiet;                  // the hidden signs, and their pictures. In the last bit of a picture: the game knows that it isn't needed
static Stand g_at[ROWS][WIDE];                   // where the building of a hidden sign stands
enum { TOLD = 1 };
static uint32_t number_of(const void *p) { return (uint32_t)((uintptr_t)p >> 3) * 2654435761u >> 16; }
static uintptr_t *find(Known *k, const void *p) {
    uintptr_t *row = k->who[number_of(p) % ROWS];
    for (int i = 0; i < WIDE; i++) if ((row[i] & ~(uintptr_t)TOLD) == (uintptr_t)p) return &row[i];
    return NULL;
}
static uintptr_t *add(Known *k, const void *p) {
    static uint32_t next;
    uintptr_t *row = k->who[number_of(p) % ROWS], *at = &row[++next % WIDE];
    for (int i = 0; i < WIDE; i++) if (!row[i]) at = &row[i];
    *at = (uintptr_t)p;
    return at;
}
static uint32_t g_frames;
static bool g_moved = true;                      // the map, since the frame before
static unsigned g_hidden_changes;                // others are hidden
static unsigned g_quiet_changes;                 // other pictures aren't needed any more, or are again

// ---- what is in a tree, in a row ----------------------------------------------------------------------------------------------
typedef struct Node Node;                        // (of a std::map. Its end counts as a node as well)
struct Node { Node *right, *left, *up; uint32_t color; const void *key; void *value; };
typedef struct { Node *last, *first, *root; uint32_t a, count; } End;
typedef struct {
    const End *end;
    End was;
    bool read;
    unsigned changes;
    int n, room;
    const Node **node;
    const Node **needed;                         // the pictures that are needed, and from `n` backwards those that aren't, but the game wasn't told yet
    int needs, untold;
    unsigned for_changes, for_quiet;             // that was found out when `changes` and g_quiet_changes were these
} Row;
enum { TREES = 8 };
static Row g_rows[TREES];
static Node *(*g_next)(const Node *n);
static void (*g_put_in)(Node *n, Node *parent, const End *end, uint32_t side);
static void (*g_take_out)(Node *n, const End *end);
static void changed(const End *end) { for (int i = 0; i < TREES; i++) if (g_rows[i].end == end) g_rows[i].read = false; }
static void put_in(Node *n, Node *parent, const End *end, uint32_t side) { changed(end); g_put_in(n, parent, end, side); }
static void take_out(Node *n, const End *end) { changed(end); g_take_out(n, end); }
static bool is_right(const Row *r) { return r->read && r->was.first == r->end->first && r->was.last == r->end->last && r->was.root == r->end->root && r->was.count == r->end->count; }
static Row *row_of(const End *end) {             // NULL: no memory. Look at `read` for whether it is still right
    static int next;
    Row *r = NULL;
    for (int i = 0; i < TREES && !r; i++) if (g_rows[i].end == end) r = &g_rows[i];
    if (!r) { r = &g_rows[next++ % TREES]; r->end = end; r->read = false; r->changes++; }
    if (is_right(r)) return r;
    if ((int)end->count > r->room) {
        const int room = (int)end->count + 200;
        const Node **more = realloc(r->node, (size_t)room * 2 * sizeof *more);
        if (!more) return NULL;
        r->node = more;
        r->needed = more + room;
        r->room = room;
    }
    r->n = 0;
    for (const Node *n = end->first; n != (const Node *)(const void *)end && r->n < r->room; n = g_next(n)) r->node[r->n++] = n;
    r->was = *end;
    r->read = true;
    r->changes++;
    return r;
}

// ---- where they are ------------------------------------------------------------------------------------------------------------
static bool g_all;                               // the game goes through all of them just now
static const Part *g_followed;

static void (*g_move)(char *signs, Part *sign, uint32_t seconds, uint32_t a);
static void (*g_show)(Part *part, uint32_t on);

void farsigns_begin(void) { g_frames++; g_all = true; g_moved = view_moved(); }
void farsigns_end(void) { g_all = false; }
void farsigns_follow(const Part *sign) { g_followed = sign; }

enum { ANIMATED = 0x300, PICTURE = 8 };          // two kinds of parts
static void be_quiet(const Part *p, bool quiet, int depth) {
    if (p->kind == ANIMATED || p->kind == PICTURE) {
        uintptr_t *known = find(&g_quiet, p);
        if (quiet && !known) { add(&g_quiet, p); g_quiet_changes++; }
        else if (!quiet && known) { *known = 0; g_quiet_changes++; }
    } else if ((p->kind & CONTAINER) && p->parts && depth < 4)
        for (Part **q = p->parts->first; q != p->parts->last; q++) if (*q) be_quiet(*q, quiet, depth + 1);
}
static Stand stand_of(const Owner *o) {
    if (!((int (*)(const Owner *))o->functions[IS_BUILDING])(o)) return faraway_stand(o);
    float at[3] = { 0 };
    ((void (*)(const Owner *, float *))o->functions[PLACE])(o, at);
    return (Stand){ at[0], at[2], 0, 0 };
}
// The game moves one of them. Is it outside the picture? Then where it stands is in `at`
static bool move_one(char *signs, Part *sign, uint32_t seconds, uint32_t a, Stand *at) {
    const bool stays = g_all && (AT(uint8_t, sign, STATE) & STAYS) && sign != g_followed;
    g_move(signs, sign, seconds, a);
    uintptr_t *hidden = find(&g_hidden, sign);
    const Owner *owner = AT(const Owner *, sign, OWNER);
    if (stays && owner) {
        *at = stand_of(owner);
        if (view_misses(at)) {
            if (!hidden) { hidden = add(&g_hidden, sign); g_hidden_changes++; }
            g_at[0][hidden - g_hidden.who[0]] = *at;
            be_quiet(sign, true, 0);
            sign->visible = false;
            g_show(sign, 0);
            return true;
        }
    }
    if (hidden) { *hidden = 0; g_hidden_changes++; }
    be_quiet(sign, false, 0);                    // (always: this may be a new one that lies where a hidden one was)
    return false;
}
static void move(char *signs, Part *sign, uint32_t seconds, uint32_t a) {    // from anywhere else in the game
    Stand at;
    move_one(signs, sign, seconds, a, &at);
}
static uintptr_t g_base;
enum { TIME_LEFT = 276, SORT = 288, STAYS_FOR_GOOD = 32, GAME = 0x1a455b8, SORTS = 80, SORT_LIST = 920, SORT_SIZE = 16, GOES_BY_ITSELF = 10, MAY_GO = 260 };
enum { USUAL = 2, IN_FRAMES = 24, FEW = 24, MOST_AT_ONCE = 64, MOST_US = 4000 };
static bool goes_by_itself(const Part *sign) {
    const char *sorts = *(const char *const *)(*(const char *const *)(g_base + GAME) + SORTS);
    return !(AT(uint8_t, sign, STATE) & STAYS_FOR_GOOD) && (*(const char *const *)(sorts + SORT_LIST))[AT(int, sign, SORT) * SORT_SIZE + GOES_BY_ITSELF];
}

// All of them, once a frame
typedef struct { Part *sign; uint32_t number; bool hidden, goes; Stand at; } Sign;                             // goes: to the player, by itself
static struct { Sign *it; int n, room; const Row *of; unsigned changes; } g_signs;
static bool write_down(const End *end) {
    const Row *r = row_of(end);
    if (!r) return false;
    if (g_signs.of == r && g_signs.changes == r->changes) return true;
    if (r->n > g_signs.room) {
        Sign *more = realloc(g_signs.it, (size_t)(r->n + 200) * sizeof *more);
        if (!more) return false;
        g_signs.it = more;
        g_signs.room = r->n + 200;
    }
    g_signs.n = r->n;
    g_signs.of = r;
    g_signs.changes = r->changes;
    for (int i = 0; i < r->n; i++) {
        Part *sign = r->node[i]->value;
        const uintptr_t *hidden = find(&g_hidden, sign);
        g_signs.it[i] = (Sign){ sign, number_of(sign), hidden != NULL, goes_by_itself(sign), hidden ? g_at[0][hidden - g_hidden.who[0]] : (Stand){ 0 } };
    }
    return true;
}
static void move_all(char *signs, uint32_t seconds) {
    const End *end = (const End *)(const void *)(signs + 20);
    if (!write_down(end)) {
        for (const Node *n = end->first; n != (const Node *)(const void *)end; n = g_next(n)) move(signs, n->value, seconds, 1);
        return;
    }
    for (int i = 0; i < g_signs.n; i++) {
        Sign *s = &g_signs.it[i];
        if (s->hidden && (s->number ^ g_frames) % ASKED && s->sign != g_followed && (!g_moved || view_misses(&s->at))) continue;
        const Part *sign = s->sign;
        s->hidden = move_one(signs, s->sign, seconds, 1, &s->at);
        if (g_signs.of->read) continue;
        if (!write_down(end)) return;            // somebody came or went meanwhile: go on behind this one
        int k = 0;
        while (k < g_signs.n && g_signs.it[k].sign != sign) k++;
        if (k < g_signs.n) i = k;
    }
}

typedef struct { uint8_t a[48]; End end; } Signs;                            // a tree with the pictures of all signs: from what shows it to its name
static void (*g_all_over)(void *next, Signs *s, void *sign, uint32_t a, uint32_t b);                     // its animation has ended: the sign goes
// Money and points that lie on the ground go to the player by themselves after a while, each when its time has run out, but only two in a frame. In a late town one tap
// collects a whole neighbourhood, some hundred bills: they lay there for minutes, each a drawing of its own, and at most half the frames were left. (And in 0.4.5 this was
// asked in every fourth frame only, so it took four times as long.) Here
// - those that can't be seen go at once,
// - and of the others the more at a time the more there are: any heap is gone in a second.
static void (*g_run_out)(char *signs, uint32_t seconds);
static int (*g_is_busy)(void);
static void run_out(char *signs, uint32_t seconds) {
    const End *end = (const End *)(const void *)(signs + 20);
    float t;
    memcpy(&t, &seconds, sizeof t);
    if (!*(const char *const *)(g_base + GAME) || !write_down(end)) { g_run_out(signs, seconds); return; }
    if (g_is_busy()) return;
    Part *go[MOST_AT_ONCE];
    int ready = 0, waiting = 0, n = 0;
    for (int i = 0; i < g_signs.n; i++) {
        const Sign *s = &g_signs.it[i];
        if (!s->goes) continue;
        waiting++;
        float *left = &AT(float, s->sign, TIME_LEFT);
        if ((*left -= t) <= 0) ready++;
    }
    if (!waiting || !AT(uint8_t, signs, MAY_GO)) return;
    const int most = ready > USUAL * IN_FRAMES ? ready / IN_FRAMES : USUAL;
    int seen = 0;
    for (int i = 0; i < g_signs.n && n < MOST_AT_ONCE; i++) {                // (first written down: the list changes when one goes)
        const Sign *s = &g_signs.it[i];
        if (!s->goes) continue;
        const bool far = s->hidden && waiting > FEW;
        if (far || (AT(float, s->sign, TIME_LEFT) <= 0 && seen < most)) { go[n++] = s->sign; seen += !far; }
    }
    const uint64_t from = plat_us();
    for (int i = 0; i < n && (i < USUAL || plat_us() - from < MOST_US); i++) { uint32_t next[2]; g_all_over(next, (Signs *)(void *)signs, go[i], 1, 1); }
}

// ---- the windows' way through all of them --------------------------------------------------------------------------------------
// The signs are parts of a window as well. Twice in a frame the game goes through all windows with all their parts: where are they on the screen, and
// then to draw them. For that time the hidden signs are taken out of the list of parts.
typedef struct { Part **first, **last, **end; } PartList;
_Static_assert(sizeof(PartList) == 3 * sizeof(void *) && offsetof(PartList, last) == offsetof(Parts, last), "the game's layout");
enum { MANY = 100, SPARE = 32 };
static struct { PartList *of, was; Part **all, **few; int n, k, room; unsigned changes; } g_window;
static bool copy_few(PartList *l, int n) {       // those that aren't hidden
    if (g_window.of == l && g_window.n == n && g_window.changes == g_hidden_changes && !memcmp(g_window.all, l->first, (size_t)n * sizeof *l->first)) return true;
    if (n + SPARE > g_window.room) {
        const int room = n + 200 + SPARE;
        free(g_window.all);
        g_window.of = NULL;
        g_window.room = 0;
        if (!(g_window.all = malloc((size_t)room * 2 * sizeof *g_window.all))) return false;
        g_window.few = g_window.all + room;
        g_window.room = room;
    }
    memcpy(g_window.all, l->first, (size_t)n * sizeof *l->first);
    g_window.of = l;
    g_window.n = n;
    g_window.changes = g_hidden_changes;
    g_window.k = 0;
    for (int i = 0; i < n; i++) if (!find(&g_hidden, l->first[i])) g_window.few[g_window.k++] = l->first[i];
    return true;
}
static PartList *take_out_hidden(const char *windows) {
    for (Part **at = AT(Part **, windows, 4); at != AT(Part **, windows, 8); at++) {
        PartList *l = *at && ((*at)->kind & CONTAINER) ? (PartList *)(void *)(*at)->parts : NULL;
        if (!l || l->last - l->first < MANY) continue;
        if (!copy_few(l, (int)(l->last - l->first))) return NULL;
        g_window.was = *l;
        *l = (PartList){ g_window.few, g_window.few + g_window.k, g_window.few + g_window.k + SPARE };
        return l;
    }
    return NULL;
}
static void put_back(PartList *l) {
    if (!l) return;
    const PartList now = *l;
    *l = g_window.was;
    if (now.first == g_window.few && now.last == g_window.few + g_window.k) return;
    static bool told;                            // (was never seen. Nothing goes in or out on these ways)
    if (!told) LOGE("signs", "a list of signs changed while the hidden ones were out of it: %d of %d, now %d", g_window.k, g_window.n, (int)(now.last - now.first));
    told = true;
    g_window.of = NULL;
}
static void (*g_place_all)(char *windows);
static void (*g_draw_all)(char *windows, uint32_t a, uint32_t b, uint32_t c);
static void place_all(char *windows) {
    PartList *l = take_out_hidden(windows);
    g_place_all(windows);
    put_back(l);
}
static void draw_all(char *windows, uint32_t a, uint32_t b, uint32_t c) {
    PartList *l = take_out_hidden(windows);
    g_draw_all(windows, a, b, c);
    put_back(l);
}

// ---- the pictures -------------------------------------------------------------------------------------------------------------
_Static_assert(offsetof(Signs, end) == 48, "the game's layout");
enum { NEXT_STEP = 5, GOES_ON = 2, IS_OVER = 17, SIZE = 9 };
typedef struct { const uintptr_t *functions; } Animation;
static Part *part_of(const Node *n) { return (Part *)(uintptr_t)n->key; }
static const char *(*g_name_of)(const void *picture);
static void (*g_key_of)(uint32_t key[2], const char *name, uint32_t a, uint32_t b);
static void (*g_ask)(void *pages, const uint32_t key[3], uint32_t distance, int size, uint32_t a, uint32_t b, uint32_t c);
static void *(*g_look_up)(void *pages, const uint32_t key[3]);
static void (*g_give)(Part *part, void *picture);
static void *const *g_pages;


static Row *needed(const Signs *s) {
    Row *r = row_of(&s->end);
    if (!r || (r->for_changes == r->changes && r->for_quiet == g_quiet_changes)) return r;
    r->needs = r->untold = 0;
    for (int i = 0; i < r->n; i++) {
        const uintptr_t *quiet = find(&g_quiet, part_of(r->node[i]));
        if (!quiet) r->needed[r->needs++] = r->node[i];
        else if (!(*quiet & TOLD)) r->needed[r->n - ++r->untold] = r->node[i];
    }
    r->for_changes = r->changes;
    r->for_quiet = g_quiet_changes;
    return r;
}
static void ask_all(Signs *s) {
    const Row *r = needed(s);
    for (int i = 0; r && i < r->needs; i++) {
        uint32_t key[3] = { 0 };
        g_key_of(key, g_name_of(r->needed[i]->value), 1, 0);
        g_ask(*g_pages, key, 0, SIZE, 0, 0, 1);
    }
}
static void give_all(Signs *s) {
    Row *r = needed(s);
    for (int i = 0; r && i < r->needs + r->untold; i++) {
        const Node *n = r->needed[i < r->needs ? i : r->n - 1 - (i - r->needs)];
        Part *part = part_of(n);
        uint32_t key[3] = { 0 };
        g_key_of(key, g_name_of(n->value), 1, 0);
        void *picture = g_look_up(*g_pages, key);
        if (part->kind == ANIMATED) {
            const Animation *a = AT(const Animation *, part, 168);
            ((void (*)(const Animation *, void *))a->functions[NEXT_STEP])(a, picture);
        } else if (part->kind == PICTURE) g_give(part, picture);
        if (i < r->needs) continue;
        uintptr_t *quiet = find(&g_quiet, part);
        if (quiet) *quiet |= TOLD;
    }
    if (r) r->untold = 0;
}
static void go_on(Signs *s, uint32_t seconds) {  // the animations of all signs
    enum { MOST = 64 };
    void *over[MOST];
    int n = 0;
    float t;
    memcpy(&t, &seconds, sizeof t);
    const Row *r = needed(s);
    for (int i = 0; r && i < r->needs; i++) {
        const Part *part = part_of(r->needed[i]);
        if (part->kind != ANIMATED) continue;
        const Animation *a = AT(const Animation *, part, 168);
        ((void (*)(const Animation *, int))a->functions[GOES_ON])(a, (int)(t * 1000));
        if (((int (*)(const Animation *))a->functions[IS_OVER])(a) && n < MOST) over[n++] = ((void **)r->needed[i]->value)[1];
    }
    for (int i = 0; i < n; i++) { uint32_t next[2]; g_all_over(next, s, over[i], 0, 1); }
}

#define MOVE 0x118cdf0u                          // void (signs, sign, seconds, ...)
#define MOVE_ALL 0x1197d88u                      // in the frame of the signs: r4 all of them, r9 the seconds; then a loop
#define MOVED_ALL 0x1197dc0u
#define GO_ON 0x1199040u                         // void (signs, seconds)
#define ALL_OVER 0x118a588u
#define RUN_OUT 0x1197660u                       // void (signs, seconds)
#define PLACE_ALL 0x1199324u                     // void (windows): all windows with all their parts
#define DRAW_ALL 0x118aeb0u
#define PUT_IN 0x1368a34u                        // into and out of any tree of the game
#define TAKE_OUT 0x1368cd8u
#define SHOW 0x13045b4u                          // void (part, on)
#define ASK_ALL 0x11991a4u                       // void (signs): asks for the picture of each
#define GIVE_ALL 0x1199250u                      // void (signs): the pictures are there
void farsigns_apply(const SoModule *m) {
    static const struct { uint32_t at, code[4]; } known[] = {
        { MOVE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b10u } }, { SHOW, { 0xe5d020a5u, 0xe5c010a5u, 0xe1520001u, 0x012fff1eu } },
        { ASK_ALL, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe5904034u } }, { GIVE_ALL, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu, 0xe5904034u } },
        { MOVE_ALL, { 0xe5946018u, 0xe2845014u, 0xe1560005u, 0x0a000009u } }, { GO_ON, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe5905034u } },
        { ALL_OVER, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe1a09001u } }, { PUT_IN, { 0xe92d48f0u, 0xe28db010u, 0xe3a07000u, 0xe3530000u } },
        { PLACE_ALL, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b04u } }, { DRAW_ALL, { 0xe92d4df0u, 0xe28db018u, 0xe24dd010u, 0xe1a04000u } },
        { TAKE_OUT, { 0xe92d48f0u, 0xe28db010u, 0xe281c008u, 0xe8904010u } }, { RUN_OUT, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xed2d8b02u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof known / sizeof *known; i++)
        if (memcmp((const void *)(m->base + known[i].at), known[i].code, sizeof known[i].code)) {
            LOGW("patch", "all signs are moved in every frame: the library is not the one it was written for (%#x)", (unsigned)known[i].at);
            return;
        }
    g_base = m->base;
    g_is_busy = (int (*)(void))(m->base + 0x111adc8u);
    g_next = (Node *(*)(const Node *))(m->base + 0x13688a0u);
    g_name_of = (const char *(*)(const void *))(m->base + 0x12dae48u);
    g_key_of = (void (*)(uint32_t *, const char *, uint32_t, uint32_t))(m->base + 0x12db140u);
    g_ask = (void (*)(void *, const uint32_t *, uint32_t, int, uint32_t, uint32_t, uint32_t))(m->base + 0x134c07cu);
    g_look_up = (void *(*)(void *, const uint32_t *))(m->base + 0x134c4d0u);
    g_give = (void (*)(Part *, void *))(m->base + 0x1309db4u);
    g_pages = (void *const *)(m->base + 0x1a546c4u);
    g_show = (void (*)(Part *, uint32_t))(m->base + SHOW);
    g_move = (void (*)(char *, Part *, uint32_t, uint32_t))so_hook_keep(m->base + MOVE, (void *)move);
    g_run_out = (void (*)(char *, uint32_t))so_hook_keep(m->base + RUN_OUT, (void *)run_out);
    g_all_over = (void (*)(void *, Signs *, void *, uint32_t, uint32_t))(m->base + ALL_OVER);
    g_put_in = (void (*)(Node *, Node *, const End *, uint32_t))so_hook_keep(m->base + PUT_IN, (void *)put_in);
    g_take_out = (void (*)(Node *, const End *))so_hook_keep(m->base + TAKE_OUT, (void *)take_out);
    const uint32_t loop[6] = { 0xe1a00004u /* mov r0, r4 */, 0xe1a01009u /* mov r1, r9 */, 0xe59fc004u /* ldr ip, [pc, #4] */, 0xe12fff3cu /* blx ip */,
                               0xea000000u | (MOVED_ALL - (MOVE_ALL + 16) - 8) >> 2, (uint32_t)(uintptr_t)move_all };
    plat_code_write((void *)(m->base + MOVE_ALL), loop, sizeof loop);
    plat_flush_code((void *)(m->base + MOVE_ALL), sizeof loop);
    g_place_all = (void (*)(char *))so_hook_keep(m->base + PLACE_ALL, (void *)place_all);
    g_draw_all = (void (*)(char *, uint32_t, uint32_t, uint32_t))so_hook_keep(m->base + DRAW_ALL, (void *)draw_all);
    so_hook_arm(m->base + GO_ON, (void *)go_on);
    so_hook_arm(m->base + ASK_ALL, (void *)ask_all);
    so_hook_arm(m->base + GIVE_ALL, (void *)give_all);
    LOGI("patch", "signs outside the picture are hidden");
}
