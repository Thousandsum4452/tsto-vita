// What has been done how often.
//
// For its quests the game remembers everything that was ever done in the town: which job, by whom, at which building, and how often.
// Each kind of thing has a list, one entry linked to the next, and a new one goes to its end. Whenever a job is done the
// game goes through the whole list to find its entry, and every quest that wants a job done goes through all of it after
// each event. A town that has been played for years has lists of 4,000 entries, the biggest one we have seen 55,900: that one never
// got past its first frame, since each of its 7,861 buildings makes such an event.
//
// Here is an index of the long lists, by the job, the person and the building. It learns new entries by following the list from the
// last one it knows. The game's own comparison still says what counts as the same.
#include "history.h"
#include "../core/log.h"
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { KINDS = 263, FIELDS = 3, SHORT = 48 };    // lists; numbers in a key that are looked at; up to here a list is just gone through
typedef struct Entry { const int32_t *key; struct Entry *next; int32_t count, kind; } Entry;
typedef struct { Entry *first[KINDS]; } History; // (the start of the game's object)
typedef int (*Same)(int kind, const int32_t *entry, const int32_t *wanted);

typedef struct { uint32_t *next, *head, *tail, rows; } Rows;                 // by one of the numbers. Numbers of entries + 1; 0: none. rows: a power of two
typedef struct {
    Entry *first, *last;                         // as far as it is known
    uint32_t n, room;
    Entry **entry;
    Rows by[FIELDS];                             // made when somebody asks by it: nearly always the first does it. (Up to 0.4.4 all were made: 5 MB in the biggest town)
} Index;
static const History *g_history;                 // whose lists these are
static Index g_index[KINDS];
static Same g_same;
static int (*g_sum)(const History *h, int kind, const int32_t *wanted);
static void *(*g_clear[4])(void *h);

static void forget_rows(Rows *r) { free(r->next); free(r->head); free(r->tail); memset(r, 0, sizeof *r); }
static void forget(Index *x) {
    free(x->entry);
    for (int f = 0; f < FIELDS; f++) forget_rows(&x->by[f]);
    memset(x, 0, sizeof *x);
}
static void forget_all(void) {
    for (int k = 0; k < KINDS; k++) if (g_index[k].entry) forget(&g_index[k]);
    g_history = NULL;
}

// How many numbers the key of such an entry has (what the game compares, 0xf73e6c). 0: not a list for us
static int fields_of(int kind) {
    if ((kind >= 16 && kind <= 20) || kind == 161 || kind == 35 || kind == 39) return 3;                   // (of 4, some of them)
    return kind == 71 ? 2 : kind == 41 || kind == 78 || kind == 175 ? 1 : 0;
}
static uint32_t row_of(const Rows *r, int32_t value) { return ((uint32_t)value * 2654435761u >> 7) & (r->rows - 1); }
static void put_in_row(Rows *r, uint32_t i, int32_t value) {
    const uint32_t row = row_of(r, value);
    r->next[i] = 0;
    if (r->tail[row]) r->next[r->tail[row] - 1] = i + 1; else r->head[row] = i + 1;
    r->tail[row] = i + 1;
}
static bool make_rows(Index *x, int f) {
    Rows *r = &x->by[f];
    forget_rows(r);
    r->rows = x->room / 4;
    r->next = malloc(x->room * sizeof *r->next);
    r->head = calloc(r->rows, sizeof *r->head);
    r->tail = calloc(r->rows, sizeof *r->tail);
    if (!r->next || !r->head || !r->tail) { forget_rows(r); return false; }
    for (uint32_t i = 0; i < x->n; i++) put_in_row(r, i, x->entry[i]->key[f]);
    return true;
}
static bool grow(Index *x) {
    const uint32_t room = x->room ? x->room * 2 : 256;
    Entry **entry = realloc(x->entry, room * sizeof *entry);
    bool ok = entry != NULL;
    if (ok) { x->entry = entry; x->room = room; }
    for (int f = 0; ok && f < FIELDS; f++) ok = !x->by[f].rows || make_rows(x, f);
    if (!ok) forget(x);
    return ok;
}
// The index of a list as it is now; NULL: it is short, or there is no memory
static Index *index_of(const History *h, int kind) {
    if (kind < 0 || kind >= KINDS || !fields_of(kind)) return NULL;
    if (h != g_history) { forget_all(); g_history = h; }
    Index *x = &g_index[kind];
    Entry *first = h->first[kind];
    if (x->first != first) forget(x);
    if (!first) return NULL;
    if (!x->first) {
        int n = 0;
        for (const Entry *e = first; e && n <= SHORT; e = e->next) n++;
        if (n <= SHORT) return NULL;
    }
    for (Entry *e = x->first ? x->last->next : first; e; e = e->next) {
        if (x->n == x->room && !grow(x)) return NULL;
        x->entry[x->n] = e;
        for (int f = 0; f < FIELDS; f++) if (x->by[f].rows) put_in_row(&x->by[f], x->n, e->key[f]);
        x->n++;
        x->first = first;
        x->last = e;
    }
    return x;
}

// Every entry that is the same has the same number here, so only those need to be looked at. -1: none (-1 and -2 stand for many)
static int field_to_use(int kind, const int32_t *wanted) {
    for (int f = 0, n = fields_of(kind); f < n; f++) if (wanted[f] >= 0) return f;
    return -1;
}

// The numbers of those that may be the same are linked, from here on; false: there is no memory for the rows
static bool rows_for(Index *x, int f, const int32_t *wanted, const uint32_t **next, uint32_t *first) {
    if (!x || f < 0 || (!x->by[f].rows && !make_rows(x, f))) return false;
    const Rows *r = &x->by[f];
    *next = r->next;
    *first = r->head[row_of(r, wanted[f])];
    return true;
}

// The first entry like this one, and the last of the list (for a new one)
Entry *history_find(const History *h, int kind, const int32_t *wanted, Entry **last);
Entry *history_find(const History *h, int kind, const int32_t *wanted, Entry **last) {
    Index *x = index_of(h, kind);
    const uint32_t *next;
    uint32_t i;
    if (rows_for(x, field_to_use(kind, wanted), wanted, &next, &i)) {
        *last = x->last;
        for (; i; i = next[i - 1])
            if (g_same(kind, x->entry[i - 1]->key, wanted)) return x->entry[i - 1];
        return NULL;
    }
    *last = NULL;
    for (Entry *e = h->first[kind]; e; e = e->next) {
        if (g_same(kind, e->key, wanted)) return e;
        *last = e;
    }
    return NULL;
}

static int sum(const History *h, int kind, const int32_t *wanted) {
    Index *x = index_of(h, kind);
    const uint32_t *next;
    uint32_t i;
    if (!rows_for(x, field_to_use(kind, wanted), wanted, &next, &i)) return g_sum(h, kind, wanted);
    int all = 0;
    for (; i; i = next[i - 1])
        if (g_same(kind, x->entry[i - 1]->key, wanted)) all += x->entry[i - 1]->count;
    return all;
}

// The places where the game empties its lists, or makes new ones
#define CLEARED(i) static void *cleared_##i(void *h) { forget_all(); return g_clear[i](h); }
CLEARED(0) CLEARED(1) CLEARED(2) CLEARED(3)

uintptr_t g_history_found, g_history_not_found;  // read by patches.S
extern void history_find_entry(void);

typedef struct { uint32_t at, code[4]; } Place;
static const Place g_clears[4] = { { 0xf73608u, { 0xe92d4bf0u, 0xe28db018u, 0xe1a09000u, 0xe3a06000u } }, { 0xf73560u, { 0xe92d4830u, 0xe28db008u, 0xe300141cu, 0xe1a04000u } },
                                   { 0xf73594u, { 0xe92d4830u, 0xe28db008u, 0xe300141cu, 0xe1a04000u } }, { 0xf735d0u, { 0xe92d4830u, 0xe28db008u, 0xe300141cu, 0xe1a04000u } } };
static const Place g_find = { 0xf73844u, { 0xe7980104u /* ldr r0, [r8, r4, lsl #2] */, 0xe3a0a001u, 0xe5c8ac54u, 0xe3500000u } };
static const Place g_sums = { 0xf73e14u, { 0xe92d48f0u, 0xe28db010u, 0xe7907101u, 0xe3570000u } };

void history_apply(const SoModule *m) {
    if (!m) return;
    const uintptr_t b = m->base;
    #define IS(p) (!memcmp((const void *)(b + (p).at), (p).code, sizeof (p).code))
    if (!IS(g_find) || !IS(g_sums) || !IS(g_clears[0]) || !IS(g_clears[1]) || !IS(g_clears[2]) || !IS(g_clears[3])) {
        LOGW("patch", "what has been done is looked up the slow way: the library is not the one it was written for");
        return;
    }
    void *const ours[4] = { cleared_0, cleared_1, cleared_2, cleared_3 };
    bool ok = true;
    for (int i = 0; ok && i < 4; i++) ok = (g_clear[i] = (void *(*)(void *))so_hook_keep(b + g_clears[i].at, ours[i])) != NULL;
    if (!ok) return;                             // (nothing has changed: these only call the originals)
    g_same = (Same)(b + 0xf73e6cu);
    g_sum = (int (*)(const History *, int, const int32_t *))so_hook_keep(b + g_sums.at, (void *)sum);
    g_history_found = b + 0xf738ecu;
    g_history_not_found = b + 0xf73888u;
    so_hook_arm(b + g_find.at, (void *)history_find_entry);
    LOGI("patch", "what has been done is found by an index");
}
