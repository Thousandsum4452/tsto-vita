// All of one kind in one of the game's long lists.
//
// The game has a few lists of everything there is (the buildings of the town, the things in store), and whoever wants those of one kind goes through all of
// it. In a big town these are 8,000 buildings and 10,000 things, and it is asked for that by every quest and every event, thousands of times in a
// frame. When a list is asked the third time in a frame, it is put in groups here. The game's function then gets a list with only the right ones
// in it, in the same order, and does the rest itself (buildings.c, checks.c).
// The groups are good for one frame, as long as the list's ends are the same.
#include "groups.h"
#include <stdlib.h>
#include <string.h>

enum { WORTH_IT = 3, FEW = 200 };

int places_count(const Places *p) {
    return (int)(p->end.block - p->begin.block - 1) * BLOCK + (int)(p->end.at - p->end.first) + (int)(p->begin.last - p->begin.at);
}
static void *last_of(const Places *p) { return p->end.at == p->end.first ? p->end.block[-1][BLOCK - 1] : p->end.at[-1]; }

static Group *group_of(const Groups *g, uintptr_t key) {
    uint32_t i = ((uint32_t)key ^ (uint32_t)key >> 3) * 0x9e3779b1u >> 9;
    while (g->row[i &= (uint32_t)g->rows - 1].n && g->row[i].key != key) i++;
    return &g->row[i];
}

static bool make_room(Groups *g, int n) {
    if (n + BLOCK <= g->room) return true;
    const int room = (n + n / 4 + 2 * BLOCK) / BLOCK * BLOCK;
    int rows = 1024;
    while (rows < 2 * room) rows *= 2;
    free(g->it); free(g->blocks); free(g->row); free(g->group_of);
    g->it = malloc((size_t)room * sizeof *g->it);
    g->blocks = malloc((size_t)(room / BLOCK) * sizeof *g->blocks);
    g->row = malloc((size_t)rows * sizeof *g->row);
    g->group_of = malloc((size_t)room * sizeof *g->group_of);
    g->room = g->it && g->blocks && g->row && g->group_of ? room : 0;
    g->rows = rows;
    for (int i = 0; i < g->room / BLOCK; i++) g->blocks[i] = g->it + i * BLOCK;
    return g->room != 0;
}

static bool fill(Groups *g, const Places *all, KeyOf key_of) {
    const int n = places_count(all);
    if (!make_room(g, n)) return false;
    memset(g->row, 0, (size_t)g->rows * sizeof *g->row);
    for (int pass = 0; pass < 2; pass++) {
        void ***block = all->begin.block, **p = all->begin.at, **last = all->begin.last;
        for (int i = 0; i < n; i++) {
            if (pass) { if (g->group_of[i] >= 0) g->it[g->row[g->group_of[i]].from++] = *p; }
            else if (!*p) g->group_of[i] = -1;
            else {
                const uintptr_t key = key_of(*p);
                Group *one = group_of(g, key);
                one->key = key;
                one->n++;
                g->group_of[i] = (int)(one - g->row);
            }
            if (++p == last) { p = *++block; last = p + BLOCK; }
        }
        int from = 0;                            // where each begins; the second time: it is at its end by now
        for (int i = 0; i < g->rows; i++) { g->row[i].from = pass ? g->row[i].from - g->row[i].n : from; from += g->row[i].n; }
    }
    return true;
}

bool groups_only(Groups *g, const Places *all, uint32_t changes, KeyOf key_of, uintptr_t key, Places *only) {
    if ((all->end.block - all->begin.block) * BLOCK < FEW || ++g->asked < WORTH_IT) return false;
    void *first = *all->begin.at, *last = last_of(all);
    if (!first || !last) return false;
    if (!g->filled || g->begin != all->begin.at || g->end != all->end.at || g->changes != changes || g->first != first || g->last != last ||
        g->first_key != key_of(first) || g->last_key != key_of(last)) {
        g->filled = false;
        if (!fill(g, all, key_of)) return false;
        *g = (Groups){ g->asked, true, all->begin.at, all->end.at, first, last, key_of(first), key_of(last), changes, g->it, g->blocks, g->row, g->group_of, g->room, g->rows, 0 };
    }
    const Group *one = group_of(g, key);
    for (int i = 0; i < 2; i++) {
        const int at = one->n ? one->from + i * one->n : 0, block = at / BLOCK;
        *(i ? &only->end : &only->begin) = (Place){ g->it + at, g->blocks[block], g->blocks[block] + BLOCK, &g->blocks[block] };
    }
    return true;
}

// (They take half a megabyte in a big town: when nobody asked for a few seconds it is given back)
void groups_new_frame(Groups *g) {
    enum { A_WHILE = 150 };
    g->idle = g->asked ? 0 : g->idle + 1;
    if (g->room && g->idle > A_WHILE) {
        free(g->it); free(g->blocks); free(g->row); free(g->group_of);
        memset(g, 0, sizeof *g);
    }
    g->asked = 0;
    g->filled = false;
}
