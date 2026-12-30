// The order in which the buildings are drawn.
//
// What stands in front hides what is behind it, so the game keeps a list of all buildings in the order they are drawn. A new one goes in like this:
// from the end of the list back to the first that is behind it, looking at one building after the other; then from the beginning of the
// list to there, to find those that would now be on the wrong side. These are taken out and put in again, each in the same way,
// up to 20 deep. And whenever something was moved, the game makes the whole list anew, building by building.
// In a tutorial town with 100 buildings nobody notices. A late one has 7,861: 62,000 times through the list on the way
// into it, 10 of the 18 seconds of the last frame of the loading on the bench, and another second each time the list was made anew.
//
// Here it is the same search with the same result. But what it needs of every building (five numbers) lies next to each other in rows of up to
// 64 buildings, and each row says between which numbers its buildings are: nearly all the rows can be left out.
// The rows are a copy. They are trusted for one frame, as long as the game's list is as we left it and no building in it was moved.
// (bench/run.sh with CHECK_ORDER=1 does everything both ways and compares.)
#include "order.h"
#include "still.h"
#include "../core/log.h"
#include <limits.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

typedef struct Building Building;                // the game's; what is used of it:
#define AT(b, offset) (*(int32_t *)(void *)((char *)(b) + (offset)))
enum { X0 = 188, Y0 = 192, X1 = 196, Y1 = 200, X = 204, Y = 208, KNOWN = 212, HELD_BY = 292, KIND = 300, TURNED = 384 };
static inline uint8_t *known(Building *b) { return (uint8_t *)b + KNOWN; }   // are its places worked out? 0: they are old
static inline int layer(const Building *b) { return AT(*(void *const *)(const void *)((const char *)b + KIND), 36); }
static inline int ask(void *object, int function) { return (*(int (***)(void *))object)[function](object); }

// The game's list (std::deque): blocks of 64 pointers
enum { BLOCK = 64 };
typedef struct { Building **at, **first, **last, ***block; } Place;
struct Order { Building ***blocks; uint32_t room; Place begin, end; };
_Static_assert(sizeof(Order) == 40, "the game's layout");
static int count_of(const Order *o) {
    return (int)(o->end.block - o->begin.block - 1) * BLOCK + (int)(o->end.at - o->end.first) + (int)(o->begin.last - o->begin.at);
}
static Building **at_index(const Order *o, int i) {
    i += (int)(o->begin.at - o->begin.first);
    return &o->begin.block[i / BLOCK][i % BLOCK];
}

// ---- the rows ---------------------------------------------------------------------------------------------------------------
enum { ROOM = 64, FILL = 48 };
typedef struct { int32_t x0, y0, x1, y1, x; } One;
typedef struct { int32_t least, most; } Range;
typedef struct { Building **b; One *one; int n; Range x0, y0, x1, y1, x; } Row;                   // (the buildings, and the numbers of each)
static Row *g_row;
static int g_rows, g_room, g_count;

static void widen(Range *r, int v) { if (v < r->least) r->least = v; if (v > r->most) r->most = v; }
static void take_in(Row *r, const One *o) { widen(&r->x0, o->x0); widen(&r->y0, o->y0); widen(&r->x1, o->x1); widen(&r->y1, o->y1); widen(&r->x, o->x); }
static void measure(Row *r) {
    const Range none = { INT_MAX, INT_MIN };
    r->x0 = r->y0 = r->x1 = r->y1 = r->x = none;
    for (int i = 0; i < r->n; i++) take_in(r, &r->one[i]);
}
static inline bool in(int v, Range r) { return v >= r.least && v <= r.most; }

static bool new_row(int at) {
    if (g_rows == g_room) {
        int room = g_room ? g_room * 2 : 32;
        Row *more = realloc(g_row, (size_t)room * sizeof *more);
        if (!more) return false;
        g_row = more;
        g_room = room;
    }
    Building **b = malloc(ROOM * (sizeof *b + sizeof(One)));
    if (!b) return false;
    memmove(&g_row[at + 1], &g_row[at], (size_t)(g_rows - at) * sizeof *g_row);
    g_row[at] = (Row){ .b = b, .one = (One *)(void *)(b + ROOM) };
    measure(&g_row[at]);
    g_rows++;
    return true;
}
static void drop_rows(void) {
    for (int i = 0; i < g_rows; i++) free(g_row[i].b);
    g_rows = g_count = 0;
}

static bool put(int row, int at, Building *building, const One *o) {         // false: no memory
    if (row == g_rows && !new_row(row)) return false;
    if (g_row[row].n == ROOM) {
        if (!new_row(row + 1)) return false;
        Row *a = &g_row[row], *b = &g_row[row + 1];
        a->n = b->n = ROOM / 2;
        memcpy(b->b, a->b + ROOM / 2, ROOM / 2 * sizeof *b->b);
        memcpy(b->one, a->one + ROOM / 2, ROOM / 2 * sizeof *b->one);
        measure(a);
        measure(b);
        if (at > ROOM / 2) { row++; at -= ROOM / 2; }
    }
    Row *r = &g_row[row];
    memmove(&r->b[at + 1], &r->b[at], (size_t)(r->n - at) * sizeof *r->b);
    memmove(&r->one[at + 1], &r->one[at], (size_t)(r->n - at) * sizeof *r->one);
    r->b[at] = building;
    r->one[at] = *o;
    r->n++;
    take_in(r, o);
    g_count++;
    return true;
}
static void take_out(int row, int at) {
    Row *r = &g_row[row];
    r->n--;
    memmove(&r->b[at], &r->b[at + 1], (size_t)(r->n - at) * sizeof *r->b);
    memmove(&r->one[at], &r->one[at + 1], (size_t)(r->n - at) * sizeof *r->one);
    g_count--;
    if (r->n) { measure(r); return; }
    free(r->b);
    memmove(r, r + 1, (size_t)(--g_rows - row) * sizeof *r);
}

// ---- the same search ------------------------------------------------------------------------------------------------------------
typedef void (*WorkOut)(Building *b);
typedef void (*PutBefore)(Place *out, Order *o, Building **at, Building **first, Building **last, Building ***block, Building *const *b);
typedef int (*Insert)(Order *o, void *building, int depth, int *counter);
static WorkOut g_work_out;                       // the places of a building, unless they are known
static PutBefore g_put_before;
static Insert g_insert;
static int g_same, g_same_end;                   // so many at the beginning, and at the end, are as they are in the game's list
static bool g_failed;

static struct { Building **b; int n, room; } g_again;                        // those to be put in again, of all depths
static bool remember(Building *b) {
    if (g_again.n == g_again.room) {
        int room = g_again.room ? g_again.room * 2 : 256;
        Building **more = realloc(g_again.b, (size_t)room * sizeof *more);
        if (!more) return false;
        g_again.b = more;
        g_again.room = room;
    }
    g_again.b[g_again.n++] = b;
    return true;
}

static One one_of(Building *b) {
    if (!*known(b)) g_work_out(b);
    return (One){ AT(b, X0), AT(b, Y0), AT(b, X1), AT(b, Y1), AT(b, X) };
}

static int insert(Building *b, int depth, int *counter) {
    const One me = one_of(b);
    int y0 = me.y0, x1 = me.x1, y = AT(b, Y);    // (these three change on the way)
    const bool held = ask(b, 66) != 0;           // (then it isn't compared with its own)
    int row, at = 0;
    One other = me;
    bool found = false;
    for (row = g_rows - 1; row >= 0; row--) {
        const Row *r = &g_row[row];
        if (!held && !(me.x > r->x1.least && y < r->y0.most) && !(me.x > r->x0.least && y < r->y1.most) &&
            !(in(me.x0, r->x0) && in(y0, r->y0)) && !(in(me.y1, r->y1) && in(x1, r->x1))) continue;
        for (at = r->n - 1; at >= 0; at--) {
            const One *o = &r->one[at];
            if (held) { void *by = *(void **)(void *)((char *)r->b[at] + HELD_BY); if (by && ask(by, 23) == ask(b, 23)) continue; }
            if (((me.x0 == o->x0 && y0 == o->y0) || (me.y1 == o->y1 && x1 == o->x1)) && layer(b) == layer(r->b[at])) {
                const int turned = AT(b, TURNED), by = turned == 0 || turned == 1 ? -1 : turned == 2 || turned == 3 ? 1 : 0;       // two in the same place
                AT(b, Y0) = y0 = AT(b, Y0) + by;
                AT(b, X1) = x1 = AT(b, X1) - by;
                AT(b, Y) = y = AT(b, Y) + by;
                *known(b) = 0;
            }
            if ((me.x > o->x1 && y < o->y0) || (me.x > o->x0 && y < o->y1)) { other = *o; found = true; break; }
        }
        if (found) break;
    }
    int index = found ? at + 1 : 0;              // it goes behind this one, or else to the very beginning
    for (int i = 0; found && i < row; i++) index += g_row[i].n;
    const int before = g_count;
    if (found ? !put(row, at + 1, b, &me) : !put(0, 0, b, &me)) { g_failed = true; return depth; }
    if (index < g_same) g_same = index;
    if (before - index < g_same_end) g_same_end = before - index;
    if (!found) { one_of(b); return depth; }

    // Who is on the wrong side now? (The game looks up to the place in memory where the new one was to go. When less than half of the list was
    // before it, that half moved, and the new one is among those it looks at.)
    const int until = index + (index < before / 2);
    const Range want_x = y0 > other.y0 ? (Range){ me.x, INT_MAX } : (Range){ me.x0, other.x0 },
                want_y1 = y0 > other.y0 ? (Range){ other.y0, y0 } : (Range){ INT_MIN, other.y1 };
    const int first = g_again.n;
    if (y0 > other.y0 || me.x0 < other.x0) {
        static struct { int row, at; } *where;   // (as many as `remember` has)
        static int room;
        for (int i = 0, begins = 0; i < g_rows && begins < until; begins += g_row[i++].n) {
            const Row *r = &g_row[i];
            if (r->x.most < want_x.least || r->x.least > want_x.most || r->y1.most < want_y1.least || r->y1.least > want_y1.most) continue;
            for (int k = 0; k < r->n && begins + k < until; k++) {
                if (!in(r->one[k].x, want_x) || !in(r->one[k].y1, want_y1)) continue;
                const int n = g_again.n - first;
                if (n == room) {
                    void *more = realloc(where, (size_t)(room ? room * 2 : 256) * sizeof *where);
                    if (!more) { g_failed = true; return depth; }
                    where = more;
                    room = room ? room * 2 : 256;
                }
                where[n].row = i;
                where[n].at = k;
                if (depth >= 1) {
                    if (begins + k < g_same) g_same = begins + k;
                    if (before - (begins + k) < g_same_end) g_same_end = before - (begins + k);
                }
                if (!remember(r->b[k])) { g_failed = true; return depth; }
            }
        }
        if (depth >= 1) for (int n = g_again.n - first; n-- > 0;) take_out(where[n].row, where[n].at);
    }
    one_of(b);                                   // (its own places again, if they were changed)
    const int last = g_again.n;
    if (last == first) return depth;
    int result = INT_MAX;
    if (depth < 1) { ++*counter; result = depth; }
    else for (int i = first; i < last && !g_failed; i++) { int k = insert(g_again.b[i], depth - 1, counter); if (k < result) result = k; }
    g_again.n = first;
    return result;
}

// ---- between the game's list and the rows -------------------------------------------------------------------------------------------
static const Order *g_order;                     // whose rows these are
static Building **g_begin, **g_end;              // how it looked when we were done
static bool g_trusted;                           // since then nothing was moved, and it is still the same frame
static uint32_t g_changes;

static bool read_all(const Order *o) {
    drop_rows();
    const int n = count_of(o);
    for (int i = 0; i < n; i++) {
        if (i + 6 < n) __builtin_prefetch((const char *)*at_index(o, i + 6) + X0);
        Building *b = *at_index(o, i);
        const One one = one_of(b);
        if (!put(i / FILL, i % FILL, b, &one)) return false;
    }
    return true;
}

// Between two that are put in, in the same frame, a few were taken out of the game's list, and a few in it were moved: the rows can follow
enum { FEW = 64 };
static Building *g_moved[FEW];
static int g_moved_n;
static bool follow(const Order *o) {             // false: something else happened
    const int n = count_of(o);
    if (n > g_count || g_count - n > FEW) return false;
    int row = 0, at = 0;
    Building ***block = o->begin.block, **p = o->begin.at;
    for (int i = 0; i < n;) {
        if (row == g_rows) return false;
        if (at == g_row[row].n) { row++; at = 0; continue; }
        if (g_row[row].b[at] == *p) {
            at++;
            i++;
            if (++p == *block + BLOCK) p = *++block;
        } else {
            if (g_count == n) return false;
            const int rows = g_rows;
            take_out(row, at);
            if (g_rows != rows) at = 0;
        }
    }
    while (g_count > n) { if (at == g_row[row].n) { row++; at = 0; } take_out(row, at); }
    for (int i = 0; i < g_moved_n; i++)
        for (int r = 0; r < g_rows; r++) for (int k = 0; k < g_row[r].n; k++) if (g_row[r].b[k] == g_moved[i]) {
            g_row[r].one[k] = one_of(g_moved[i]);
            measure(&g_row[r]);
        }
    g_moved_n = 0;
    return true;
}

// Writes those from `index` to `end` into the game's list
static void write_back(Order *o, int index, int end) {
    int r = 0, k = index;                        // which one in which row
    while (r < g_rows && k >= g_row[r].n) k -= g_row[r++].n;
    const int place = index + (int)(o->begin.at - o->begin.first);
    Building ***block = &o->begin.block[place / BLOCK];
    for (int to = place % BLOCK; index < end;) {
        int n = end - index;
        if (n > g_row[r].n - k) n = g_row[r].n - k;
        if (n > BLOCK - to) n = BLOCK - to;
        memcpy(*block + to, g_row[r].b + k, (size_t)n * sizeof **block);
        index += n;
        if ((k += n) == g_row[r].n) { r++; k = 0; }
        if ((to += n) == BLOCK) { block++; to = 0; }
    }
}

static int insert_into(Order *o, void *building, int depth, int *counter) {
    Building *b = building;
    g_changes++;
    if (o != g_order || o->begin.at != g_begin || o->end.at != g_end || !g_trusted || count_of(o) != g_count || g_moved_n) {
        const bool same = o == g_order && g_trusted && follow(o);
        g_order = NULL;
        g_moved_n = 0;
        if (!same && !read_all(o)) return g_insert(o, b, depth, counter);
    }
    g_same = g_same_end = g_count;
    g_failed = false;
    g_again.n = 0;
    int result = insert(b, depth, counter);
    if (!g_failed) {                             // one more in the game's list, at the end or the beginning, then all that isn't in its place
        Place out;
        const Place *p = g_same > g_same_end ? &o->end : &o->begin;
        const bool back = p == &o->end;
        g_put_before(&out, o, p->at, p->first, p->last, p->block, &b);
        if (back) write_back(o, g_same, g_count); else write_back(o, 0, g_count - g_same_end);
        g_order = o;
        g_begin = o->begin.at;
        g_end = o->end.at;
        g_trusted = true;
        return result;
    }
    g_order = NULL;                              // (no memory: the game's list wasn't touched yet)
    return g_insert(o, b, depth, counter);
}

const uint32_t *order_changes(void) { return &g_changes; }
int order_slowly(Order *o, void *building, int depth, int *counter) { return g_insert(o, building, depth, counter); }
// From that order the game makes a list of what is drawn (0x1004310): the pieces of the coast and the walks, then all buildings but the hidden ones. When something is put down, each building
// that hears of it (0x10c3538) has that list made anew: over a hundred times in the biggest town, two seconds on a Vita, and each time it came out the same. So it is made for the
// first of them, and once more when the frame is over.
#define FROM_A_BUILDING 0x10c3538u
static uintptr_t g_base;
static void (*g_drawn)(void *town);
static struct { void *town; uint32_t changes; bool made, again; } g_heard;
static void drawn(void *town) {
    const bool from_a_building = (uintptr_t)__builtin_return_address(0) - g_base == FROM_A_BUILDING;
    if (from_a_building && g_heard.made && g_heard.town == town && g_heard.changes == g_changes) { g_heard.again = true; return; }
    g_heard.town = town;
    g_heard.changes = g_changes;
    g_heard.made = from_a_building;
    g_heard.again = false;
    g_drawn(town);
}
void order_new_frame(void) {
    g_trusted = false;
    if (g_heard.again && ((void *(*)(void))(g_base + 0xf096fcu))() == g_heard.town) g_drawn(g_heard.town);
    g_heard.made = g_heard.again = false;
}

// A building gets another place: its numbers are old from now on. (All in the rows have theirs worked out, and a new one doesn't yet.)
typedef void (*Move)(void *a, void *b, void *c, void *d);
static Move g_move[3];
static void moved(void *building) {
    still_not();
    if (!*known(building) || !g_trusted) return;
    if (g_moved_n == FEW) g_trusted = false; else g_moved[g_moved_n++] = building;
}
static void move_0(void *a, void *b, void *c, void *d) { moved(a); g_move[0](a, b, c, d); }
static void move_1(void *a, void *b, void *c, void *d) { moved(b); g_move[1](a, b, c, d); }
static void move_2(void *a, void *b, void *c, void *d) { moved(a); g_move[2](a, b, c, d); }
// This one takes a building out and puts it at the end
typedef int (*ToTheEnd)(void *sorter, void *building);
static ToTheEnd g_to_the_end;
static int to_the_end(void *sorter, void *building) { g_trusted = false; g_changes++; return g_to_the_end(sorter, building); }

// The whole list made anew: sorted, then every building put in again. The game does that whenever an area is selected and when it is let go, and up to three times in one frame when
// a change is confirmed or taken back: each time a third of a second on a Vita in a town of 9,000. Mostly nothing was moved, or a few were.
// So the order that came out last is kept, and only those that changed since then are taken out and put in again. A few that are gone or new since then are no trouble either
// (up to 0.5.4 test 2 they were: putting down one building in a town of 9,000 sorted them all from the start, twice, half a second each time).
typedef struct { const uintptr_t *functions; Order all; uint32_t a; Order next; } Sorter;            // next: where it is made; afterwards it is the same as `all`
_Static_assert(offsetof(Sorter, all) == 4 && offsetof(Sorter, next) == 48, "the game's layout");
enum { MOST_CHANGED = 1024 };
static int (*g_all_anew)(Sorter *s);
static int (*g_depth)(void);
static struct { Building **b; uint32_t *is; int n, room; uint32_t who[2]; } g_last;                 // is: a number for all that the order of this building depends on
static uint32_t what_is(Building *b) {
    if (!*known(b)) g_work_out(b);
    uint32_t s = 2166136261u;
    for (int k = X0; k <= Y; k += 4) s = (s ^ (uint32_t)AT(b, k)) * 16777619u;
    s = (s ^ (uint32_t)AT(b, HELD_BY)) * 16777619u;
    s = (s ^ (uint32_t)AT(b, KIND)) * 16777619u;
    return (s ^ (uint32_t)AT(b, TURNED)) * 16777619u;
}
static void who_is_there(const Order *o, uint32_t who[2]) {                    // in whatever order they are
    Building ***block = o->begin.block, **p = o->begin.at;
    who[0] = who[1] = 0;
    for (int left = count_of(o); left; left--) {
        const uint32_t s = (uint32_t)(uintptr_t)*p * 2654435761u;
        if (++p == *block + BLOCK) p = *++block;
        who[0] += s ^ s >> 15;
        who[1] ^= s * 40503u ^ s >> 13;
    }
}
static int first_in(const void *a, const void *b) {                            // as the game sorts them: from the back of the town to the front
    Building *const x = *(Building *const *)a, *const y = *(Building *const *)b;
    const int by = (AT(x, X) < AT(y, X)) - (AT(x, X) > AT(y, X));
    return by ? by : (AT(x, Y) < AT(y, Y)) - (AT(x, Y) > AT(y, Y));
}
// Those that are there now, to be crossed out one by one. (One that is gone may not even be looked at: its memory is somebody else's by now)
static struct { Building **b; uint32_t places; } g_there;
static uint32_t place_of(const Building *b) { return ((uint32_t)(uintptr_t)b * 2654435761u >> 12) & (g_there.places - 1); }
static bool list_them(const Order *o, int n) {
    uint32_t places = 1024;
    while (places < (uint32_t)n * 2) places *= 2;
    if (places != g_there.places) {
        free(g_there.b);
        g_there.places = 0;
        if (!(g_there.b = malloc(places * sizeof *g_there.b))) return false;
        g_there.places = places;
    }
    memset(g_there.b, 0, places * sizeof *g_there.b);
    Building ***block = o->begin.block, **p = o->begin.at;
    for (int left = n; left; left--) {
        uint32_t at = place_of(*p);
        while (g_there.b[at]) at = (at + 1) & (places - 1);
        g_there.b[at] = *p;
        if (++p == *block + BLOCK) p = *++block;
    }
    return true;
}
#define CROSSED_OUT ((Building *)(uintptr_t)1)
static bool cross_out(const Building *b) {
    for (uint32_t at = place_of(b); g_there.b[at]; at = (at + 1) & (g_there.places - 1)) if (g_there.b[at] == b) { g_there.b[at] = CROSSED_OUT; return true; }
    return false;
}
static void (*g_give_back)(void *);
static void make_as_long(Order *o, int n, Building *any) {                     // what is in it doesn't matter: all of it is written after that
    while (count_of(o) < n) { Place out; const Place p = o->end; g_put_before(&out, o, p.at, p.first, p.last, p.block, &any); }
    for (Place *e = &o->end; count_of(o) > n; e->at--) {
        if (e->at != e->first) continue;
        g_give_back(e->first);
        *e->block-- = NULL;
        e->first = *e->block;
        e->at = e->last = e->first + BLOCK;
    }
}
static bool only_changed(Sorter *s, int n) {
    Building *changed[MOST_CHANGED];
    int c = 0;
    uint32_t who[2];
    if (!n || !g_last.n || abs(n - g_last.n) > FEW || abs(n - count_of(&s->next)) > FEW) return false;
    who_is_there(&s->all, who);
    const bool same = n == g_last.n && who[0] == g_last.who[0] && who[1] == g_last.who[1];
    if (!same && !list_them(&s->all, n)) return false;
    g_order = NULL;
    drop_rows();
    for (int i = 0; i < g_last.n; i++) {
        Building *b = g_last.b[i];
        if (i + 6 < g_last.n) { __builtin_prefetch((const char *)g_last.b[i + 6] + X0); __builtin_prefetch((const char *)g_last.b[i + 6] + HELD_BY); }
        if (!same && !cross_out(b)) continue;
        if (what_is(b) != g_last.is[i]) {
            if (c == MOST_CHANGED) return false;
            changed[c++] = b;
            continue;
        }
        const One one = one_of(b);
        if (!put(g_count / FILL, g_count % FILL, b, &one)) return false;
    }
    for (uint32_t i = 0; !same && i < g_there.places; i++) {
        if (!g_there.b[i] || g_there.b[i] == CROSSED_OUT) continue;
        if (c == MOST_CHANGED) return false;
        changed[c++] = g_there.b[i];
    }
    qsort(changed, (size_t)c, sizeof *changed, first_in);
    g_failed = false;
    g_again.n = 0;
    int counter = 0;
    for (int i = 0; i < c && !g_failed; i++) insert(changed[i], g_depth(), &counter);
    if (g_failed || g_count != n) return false;  // (nothing was written yet)
    make_as_long(&s->next, n, g_last.b[0]);
    write_back(&s->all, 0, n);
    write_back(&s->next, 0, n);
    g_trusted = false;
    g_changes++;
    return true;
}
static int all_anew(Sorter *s) {
    const bool done = only_changed(s, count_of(&s->all));
    const int result = done ? 1 : g_all_anew(s), n = count_of(&s->all);
    g_last.n = 0;
    if (n > g_last.room) {
        const int room = n + n / 8;
        void *b = realloc(g_last.b, (size_t)room * sizeof *g_last.b);
        if (b) g_last.b = b;
        void *is = realloc(g_last.is, (size_t)room * sizeof *g_last.is);
        if (is) g_last.is = is;
        if (!b || !is) return result;
        g_last.room = room;
    }
    Building ***block = s->all.begin.block, **p = s->all.begin.at;
    for (int i = 0; i < n; i++) {
        g_last.b[i] = *p;
        if (++p == *block + BLOCK) p = *++block;
        g_last.is[i] = what_is(g_last.b[i]);
    }
    who_is_there(&s->all, g_last.who);
    g_last.n = n;
    return result;
}
// The first time all of them have to be put in, half a second on a Vita with 9,000. That was in the first selection up to 0.4.7; while the town opens nobody notices.
void order_ready(void *sorter) {
    enum { MANY = 2000 };
    Sorter *s = sorter;
    if (!s || !g_all_anew || g_last.n || count_of(&s->all) < MANY) return;
    all_anew(s);
}

#define WORK_OUT 0x10b49e8u
#define PUT_BEFORE 0x10141a0u
static const struct { uint32_t at, code[4]; void *fn, *original; } g_places[] = {
    { WORK_OUT, { 0xe92d4830u, 0xe28db008u, 0xed2d8b08u, 0xe24dd028u }, NULL, NULL },
    { PUT_BEFORE, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd024u, 0xe1a0a000u }, NULL, NULL },
    { 0xff7c4cu, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd094u, 0xe1a09000u }, (void *)insert_into, &g_insert },
    { 0x10b5330u, { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe3a00000u }, (void *)move_0, &g_move[0] },
    { 0x10b5378u, { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe3a00000u }, (void *)move_1, &g_move[1] },
    { 0x10bd404u, { 0xe92d4df0u, 0xe28db018u, 0xed2d8b02u, 0xe24dd020u }, (void *)move_2, &g_move[2] },
    { 0xf1d620u, { 0xe92d4830u, 0xe28db008u, 0xe24dd028u, 0xe1a05001u }, (void *)to_the_end, &g_to_the_end },
    { 0x1004310u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd084u, 0xe59020d4u }, (void *)drawn, &g_drawn },
    { 0xf1d764u, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd06cu, 0xe5902044u }, (void *)all_anew, &g_all_anew },
};

void order_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "the drawing order is kept the slow way: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    g_work_out = (WorkOut)(m->base + WORK_OUT);
    g_put_before = (PutBefore)(m->base + PUT_BEFORE);
    g_depth = (int (*)(void))(m->base + 0xff85ecu);
    g_give_back = (void (*)(void *))(m->base + 0x198cbf0u);
    g_base = m->base;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) {
        if (!g_places[i].fn) continue;
        void *original = so_hook_keep(m->base + g_places[i].at, g_places[i].fn);
        if (!original) { LOGW("patch", "the drawing order: no way to keep %#x", (unsigned)g_places[i].at); return; }
        memcpy(g_places[i].original, &original, sizeof original);
    }
    LOGI("patch", "buildings find their place in the drawing order faster");
}
