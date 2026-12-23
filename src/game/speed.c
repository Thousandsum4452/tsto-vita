// Faster versions of the few functions of the game that its loading spends most of its time in. They do exactly what the
// originals do. Found on the bench by looking 250 times a second where the main thread is.
//
// 1. "Is there one like this already?" The game keeps one copy of every condition its scripts name. For a new one it goes
//    through all it has (thousands), and asks for each: are you equal? The answer starts with two calls to find out what
//    kind both are: some 60 million questions on the way to the town. The loop is in the library 39 times, once for each
//    kind. It now goes to find_equal(), which keeps a table of each list by the plain fields that must agree (which ones
//    they are is read from the game's own "are you equal?"), and only asks the few that have the same.
//    In the same way each new part of a quest is looked for in the list of the numbers there are, 65 million looks: id_in_list().
// 2. Each part of a quest is looked for by its number among all there are.
// 3. The kinds of buildings, characters and things are looked for by their names.
// The names: names.c. The scripts themselves: xml.c, scripts.c, values.c.
#include "speed.h"
#include "xml.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../server/town.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// ---- 1. is there one like this already? -------------------------------------------------------------------------------
typedef struct Object { const uintptr_t *functions; } Object;
enum { DO_KIND = 10, DO_EQUAL = 16 };                                        // places in its table of functions
typedef int (*Equal)(const Object *a, const Object *b);

enum { FIELDS = 8 };
typedef struct { uint8_t at, byte; } Field;
typedef struct {
    uintptr_t equal;
    int n;                                       // fields; -1: not a function we can read
    Field f[FIELDS];
    // Its list, by those fields: the first of each row is in heads, the others follow by `next` (numbers + 1, 0 none), in
    // the order of the list. The lists only grow at their end; first and last show when that is not so.
    uint32_t *heads, *tails, *next;
    uint32_t rows, room, known;
    const struct Object *first, *last;
} Shape;
static pthread_t g_loader;                       // the thread that loads: the one that starts the library
static Shape g_shapes[128];
static int g_nshapes;

// How "are you equal?" begins: the kinds are compared, 0 is the answer when they differ
static const uint32_t g_equal_start[16] = {
    0xe92d4c70u /* push {r4-r6, sl, fp, lr} */, 0xe28db010u, 0xe1a04000u /* mov r4, r0 */, 0xe5900000u, 0xe1a05001u /* mov r5, r1 */,
    0xe5901028u /* ldr r1, [r0, #40] */, 0xe1a00004u, 0xe12fff31u /* blx r1 */, 0xe1a06000u, 0xe5950000u, 0xe5901028u, 0xe1a00005u,
    0xe12fff31u, 0xe1a01000u, 0xe3a00000u /* mov r0, #0 */, 0xe1560001u /* cmp r6, r1 */ };
#define IS_BNE(w) (((w) & 0xff000000u) == 0x1a000000u)

static void read_shape(Shape *s, uintptr_t equal) {
    s->equal = equal;
    s->n = -1;
    if (equal & 3) return;
    const uint32_t *w = (const uint32_t *)equal;
    if (memcmp(w, g_equal_start, sizeof g_equal_start) || !IS_BNE(w[16])) return;
    // Then, for each field: ldr(b) r1, [r5, #at]; ldr(b) r2, [r4, #at]; cmp r2, r1; bne
    s->n = 0;
    for (w += 17; s->n < FIELDS; w += 4) {
        uint32_t at = w[0] & 0xfff, kind = w[0] & 0xfffff000u;
        bool byte = kind == 0xe5d51000u;
        if ((kind != 0xe5951000u && !byte) || w[1] != ((byte ? 0xe5d42000u : 0xe5942000u) | at) || w[2] != 0xe1520001u || !IS_BNE(w[3]) || at > 255) break;
        s->f[s->n++] = (Field){ (uint8_t)at, byte };
    }
}

static Shape *shape_of(uintptr_t equal) {  // (only the thread that reads the scripts comes here)
    static Shape *last;
    if (last && last->equal == equal) return last;
    for (int i = 0; i < g_nshapes; i++) if (g_shapes[i].equal == equal) return last = &g_shapes[i];
    if (g_nshapes == (int)(sizeof g_shapes / sizeof *g_shapes)) return NULL;
    read_shape(&g_shapes[g_nshapes], equal);
    return last = &g_shapes[g_nshapes++];
}

static uint32_t row_of(const Shape *s, const Object *o) {
    uint32_t h = (uint32_t)o->functions[DO_KIND];                            // each kind has its own function to tell it
    for (int i = 0; i < s->n; i++) {
        const char *p = (const char *)o + s->f[i].at;
        uint32_t v = s->f[i].byte ? (uint8_t)*p : *(const uint32_t *)(const void *)p;
        h = (h ^ v) * 0x9e3779b1u;
        h ^= h >> 15;
    }
    return h & (s->rows - 1);
}

// Brings the table up to the list as it is now; false: no memory
static bool update(Shape *s, Object *const *list, uint32_t n) {
    if (s->known && (n < s->known || list[0] != s->first || list[s->known - 1] != s->last)) s->known = 0;   // another list
    if (n > s->room || !s->known) {
        uint32_t room = s->room ? s->room : 256;
        while (room < n) room *= 2;
        free(s->heads);
        free(s->next);
        s->heads = calloc(room * 2, sizeof *s->heads);
        s->next = calloc(room, sizeof *s->next);
        s->known = 0;
        s->rows = s->room = room;
        s->tails = s->heads + room;
        if (!s->heads || !s->next) { free(s->heads); free(s->next); s->heads = s->next = NULL; s->room = 0; return false; }
    }
    for (; s->known < n; s->known++) {
        uint32_t row = row_of(s, list[s->known]), at = s->known + 1;
        s->next[at - 1] = 0;
        if (s->heads[row]) s->next[s->tails[row] - 1] = at; else s->heads[row] = at;
        s->tails[row] = at;
    }
    if (n) { s->first = list[0]; s->last = list[n - 1]; }
    return true;
}

// Where in the list is the first one equal to `it`? `end`: nowhere
static Object **find_equal(const Object *it, Object **list, Object **end) {
    Equal equal = (Equal)it->functions[DO_EQUAL];
    Shape *s = shape_of((uintptr_t)equal);
    if (list == end) return end;
    if (s && s->n > 0 && update(s, list, (uint32_t)(end - list))) {
        for (uint32_t at = s->heads[row_of(s, it)]; at; at = s->next[at - 1]) if (equal(it, list[at - 1])) return &list[at - 1];
        return end;
    }
    while (list != end && !equal(it, *list)) list++;
    return list;
}

// The loop: r4 the new one, r6 and r7 the list's start and end; afterwards r6 is where it stopped
static const uint32_t g_loop[11] = {
    0xe5940000u /* ldr r0, [r4] */, 0xe5961000u /* ldr r1, [r6] */, 0xe5902040u /* ldr r2, [r0, #64] */, 0xe1a00004u, 0xe12fff32u /* blx r2 */,
    0xe3500000u, 0x1a000003u /* bne: found */, 0xe2866004u /* add r6, r6, #4 */, 0xe1570006u, 0x1afffff5u, 0xe1a06007u };

static int patch_loops(const SoModule *m) {
    uint32_t to = (uint32_t)(uintptr_t)find_equal;
    const uint32_t code[8] = {
        0xe1a00004u /* mov r0, r4 */, 0xe1a01006u /* mov r1, r6 */, 0xe1a02007u /* mov r2, r7 */,
        0xe300c000u | (to & 0xf000u) << 4 | (to & 0xfffu) /* movw ip */, 0xe340c000u | (to >> 28) << 16 | (to >> 16 & 0xfffu) /* movt ip */,
        0xe12fff3cu /* blx ip */, 0xe1a06000u /* mov r6, r0 */, 0xea000002u /* b: behind the loop */ };
    int n = 0;
    const uint32_t *w = (const uint32_t *)m->base, *end = w + m->code_size / 4 - 11;
    for (; w < end; w++) {
        if (w[0] != g_loop[0] || memcmp(w, g_loop, sizeof g_loop)) continue;
        plat_code_write((void *)(uintptr_t)w, code, sizeof code);
        plat_flush_code((void *)(uintptr_t)w, sizeof code);
        n++;
    }
    return n;
}

// The other loop: is the number `id` (at 24 in each) in the list? A table of numbers for each list, by its first one. There are
// hundreds of lists, but the game fills one after the other.
typedef struct { const void *first, *last; uint32_t known, rows, room, *ids; } Ids;       // 0 is an empty row
enum { ID_AT = 24, ID_LISTS = 8, FEW = 16 };
static Ids g_ids[ID_LISTS];
static inline uint32_t id_of(const void *o) { return *(const uint32_t *)(const void *)((const char *)o + ID_AT); }
static uint32_t *id_row(const Ids *s, uint32_t id) {
    uint32_t i = id * 0x9e3779b1u >> 7;
    while (s->ids[i &= s->rows - 1] && s->ids[i] != id) i++;
    return &s->ids[i];
}
static uint32_t id_in_list(void *const *list, uint32_t n, uint32_t id) {
    static unsigned next;
    if (id && n > FEW) {                         // (the lists only grow at their end, like those above)
        Ids *s = NULL;
        for (int i = 0; i < ID_LISTS && !s; i++) if (g_ids[i].first == list[0]) s = &g_ids[i];
        if (!s) { s = &g_ids[next++ % ID_LISTS]; s->first = NULL; }
        if (!s->first || n < s->known || list[s->known - 1] != s->last || 2 * n > s->rows) {
            s->rows = 256;
            while (s->rows < 4 * n) s->rows *= 2;
            if (s->rows > s->room) { free(s->ids); s->ids = malloc(s->rows * sizeof *s->ids); s->room = s->ids ? s->rows : 0; }
            if (s->ids) memset(s->ids, 0, s->rows * sizeof *s->ids);
            s->known = 0;
            s->first = s->ids ? list[0] : NULL;
        }
        if (s->ids) {
            for (; s->known < n; s->known++) { uint32_t k = id_of(list[s->known]); if (k) *id_row(s, k) = k; }
            s->last = list[n - 1];
            return *id_row(s, id) != 0;
        }
    }
    for (uint32_t i = 0; i < n; i++) if (id_of(list[i]) == id) return 1;
    return 0;
}
#define ID_LOOP 0xd3c0a4u
static const uint32_t g_id_loop[9] = { 0xe2660000u /* rsb r0, r6, #0 */, 0xe5912000u, 0xe5922018u /* ldr r2, [r2, #24] */, 0xe1520007u /* cmp r2, r7 */,
    0x0affff92u /* beq: found */, 0xe2811004u, 0xe2900001u, 0x3afffff8u, 0xeaffffa1u /* b: not there */ };
static bool patch_ids(const SoModule *m) {
    uint32_t to = (uint32_t)(uintptr_t)id_in_list;
    const uint32_t code[8] = {
        0xe1a00001u /* mov r0, r1 */, 0xe1a01006u /* mov r1, r6 */, 0xe1a02007u /* mov r2, r7 */,
        0xe300c000u | (to & 0xf000u) << 4 | (to & 0xfffu), 0xe340c000u | (to >> 28) << 16 | (to >> 16 & 0xfffu), 0xe12fff3cu /* blx ip */,
        0xe3500000u /* cmp r0, #0 */, 0x1affff8fu /* bne: found */ };
    void *at = (void *)(m->base + ID_LOOP);
    if (memcmp(at, g_id_loop, sizeof g_id_loop)) return false;
    plat_code_write(at, code, sizeof code);
    plat_flush_code(at, sizeof code);
    return true;
}

// ---- 2. quests and their parts -----------------------------------------------------------------------------------------
// Each part of a quest is looked for by its number, 8,000 times, and the game asks all it has, up to 8,300, one after the other. In the same
// way it looks for each quest that a late town has done or begun, 7,800 times when it is opened. While the town loads there are two tables of them.
// Most know just their own number; a few hundred have others in them, and are asked when the number is not in the table.
typedef struct TreeNode { struct TreeNode *right, *left, *up; uint32_t color; Object *it; } TreeNode;
typedef struct { uint32_t a[22]; struct { uint32_t less; TreeNode *last, *first, *root; uint32_t color, size; } tree; } Parts;       // from `last` on: the end of the tree
_Static_assert(offsetof(Parts, tree) == 88 && offsetof(Parts, tree.last) == 92 && offsetof(Parts, tree.size) == 108, "the game's layout");
enum { NUMBERS = 1 << 15 };
typedef Object *(*FindIt)(Parts *p, uint32_t id);
typedef Object *(*MakePart)(void *element, uint32_t file, int a, int b, void *tree);
static MakePart g_make_part;
typedef struct {
    uint32_t at, code[4];                        // the game's function that looks for one
    uint32_t only_own, only_own_code[4];         // the answer to "do you have number ...?" of one that only knows its own
    int do_find, id_at;                          // that question's place in the table of functions, and where the number is
    FindIt original;
    Object **row;
    const Parts *of;
    uint32_t known;                              // how many of the tree are in the table or the list
    Object **others;                             // the list: those that have others in them, in the order of the tree
    int n_others, room;
} Numbers;
static uintptr_t g_base;
static Numbers g_parts = { .at = 0xeddbf0u, .code = { 0xe92d4df0u, 0xe28db018u, 0xe24dd008u, 0xe5902010u }, .do_find = 18, .id_at = 176,
    .only_own = 0x103174cu, .only_own_code = { 0xe59020b0u /* ldr r2, [r0, #176] */, 0xe1510002u, 0x13a00000u, 0xe12fff1eu } };
static Numbers g_quests = { .at = 0xedda74u, .code = { 0xe92d4df0u, 0xe28db018u, 0xe24dd008u, 0xe590202cu }, .do_find = 16, .id_at = 12,
    .only_own = 0x10323fcu, .only_own_code = { 0xe92d4830u, 0xe28db008u, 0xe1a05000u, 0xe5900000u } };                  // (its own at 12, if there is one)

static uint32_t own_id(const Numbers *n, const Object *o) { return *(const uint32_t *)(const void *)((const char *)o + n->id_at); }
static Object **number_row(const Numbers *n, uint32_t id) {
    uint32_t i = id * 0x9e3779b1u >> 12;
    while (n->row[i &= NUMBERS - 1] && own_id(n, n->row[i]) != id) i++;
    return &n->row[i];
}
static bool know(Numbers *n, Object *o) {        // (the tree is by address, and the first that has the number is the one that is found)
    if (o->functions[n->do_find] == g_base + n->only_own) {
        Object **row = number_row(n, own_id(n, o));
        if (!*row || o < *row) *row = o;
    } else {
        if (n->n_others == n->room) {
            Object **more = realloc(n->others, (size_t)(n->room * 2 + 256) * sizeof *more);
            if (!more) return false;
            n->others = more;
            n->room = n->room * 2 + 256;
        }
        int i = n->n_others++;
        for (; i && n->others[i - 1] > o; i--) n->others[i] = n->others[i - 1];
        n->others[i] = o;
    }
    n->known++;
    return true;
}
static TreeNode *next_node(TreeNode *n) {
    if (n->right) { for (n = n->right; n->left; n = n->left) {} return n; }
    TreeNode *up = n->up;
    while (n == up->right) { n = up; up = up->up; }
    return n->right != up ? up : n;
}
static bool know_all(Numbers *n, Parts *p) {
    if (!n->row && !(n->row = malloc(NUMBERS * sizeof *n->row))) return false;
    memset(n->row, 0, NUMBERS * sizeof *n->row);
    n->of = p;
    n->known = 0;
    n->n_others = 0;
    for (TreeNode *t = p->tree.first, *end = (TreeNode *)(void *)&p->tree.last; t != end; t = next_node(t)) if (!know(n, t->it)) return false;
    return true;
}
static Object *find_number(Numbers *n, Parts *p, uint32_t id) {
    if (town_saves() || !pthread_equal(pthread_self(), g_loader)) {
        if (n->row && pthread_equal(pthread_self(), g_loader)) { free(n->row); free(n->others); n->row = n->others = NULL; n->room = 0; }
        return n->original(p, id);
    }
    if (p->tree.size > NUMBERS / 2 || p->tree.size < 64) return n->original(p, id);
    if ((!n->row || n->of != p || n->known != p->tree.size) && !know_all(n, p)) return n->original(p, id);
    // The game's own way looks in the list of those asked for before, and puts there what it finds: it gets a tree with only
    // the right one in it, or none
    Object *o = *number_row(n, id);
    for (int i = 0; !o && i < n->n_others; i++)
        if (((Object *(*)(Object *, uint32_t, int))n->others[i]->functions[n->do_find])(n->others[i], id, 1)) o = n->others[i];
    TreeNode one = { .it = o }, *end = (TreeNode *)(void *)&p->tree.last, *first = p->tree.first;
    one.up = end;
    p->tree.first = o ? &one : end;
    Object *found = n->original(p, id);
    p->tree.first = first;
    return found;
}
static Object *find_part(Parts *p, uint32_t id) { return find_number(&g_parts, p, id); }
static Object *find_quest(Parts *p, uint32_t id) { return find_number(&g_quests, p, id); }
static Object *make_part(void *element, uint32_t file, int a, int b, void *tree) {
    Object *o = g_make_part(element, file, a, b, tree);
    if (o && g_parts.row && g_parts.of && tree == (const void *)&g_parts.of->tree && pthread_equal(pthread_self(), g_loader)) know(&g_parts, o);
    return o;
}
void speed_new_frame(void) { g_quests.of = NULL; }         // (a quest gets its number a moment after it is made)

#define MAKE_PART 0xedc2d0u
static const uint32_t g_make_part_code[4] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe3a07000u };
static bool is_there(const SoModule *m, const Numbers *n) {
    return !memcmp((const void *)(m->base + n->at), n->code, sizeof n->code) && !memcmp((const void *)(m->base + n->only_own), n->only_own_code, sizeof n->only_own_code);
}
static void patch_numbers(const SoModule *m) {
    g_base = m->base;
    if (!memcmp((const void *)(m->base + MAKE_PART), g_make_part_code, sizeof g_make_part_code) && is_there(m, &g_parts)) {
        g_make_part = (MakePart)so_hook_keep(m->base + MAKE_PART, (void *)make_part);
        if (g_make_part) g_parts.original = (FindIt)so_hook_keep(m->base + g_parts.at, (void *)find_part);
    }
    if (is_there(m, &g_quests)) g_quests.original = (FindIt)so_hook_keep(m->base + g_quests.at, (void *)find_quest);
}

// ---- 3. buildings, characters and things by their names -------------------------------------------------------------------
// Each of the three has a list (3,400 kinds of buildings) and a tree of those that were asked for before. One that wasn't is looked for from the
// start of the list to its end, and that is where every new one begins: is there one of that name already? Here the list's names
// are in a table. The game's function then gets a list with only the right one in it, or none, and does the rest itself.
// The kinds of buildings are looked for by their number too, for every quest that needs one: 17,000 times in the biggest town.
typedef struct { uint32_t name, place; } Named;                              // place: in the list, 1 is the first; 0: this row is empty
typedef struct { char **first, **end; } List;
typedef void *(*ByName)(char *owner, uintptr_t name);
typedef struct {
    uint32_t at, code[4];                        // the game's function
    uint16_t list, name_at;                      // where the owner has its list, and a thing its name (or number)
    bool by_place;                               // the name comes by its place in memory
    ByName original;
    const char *owner;                           // whose list is in the table
    char *first, *last;                          // its first one, the last one known
    size_t known;
    uint32_t rows, room;
    Named *row;
} Finder;
static Finder g_finders[4] = {
    { .at = 0xdcf124u, .code = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd004u, 0xe1a09001u }, .list = 36, .name_at = 32, .by_place = true },
    { .at = 0x1083da0u, .code = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu, 0xe1a04001u }, .list = 60, .name_at = 36 },
    { .at = 0x109ff50u, .code = { 0xe92d48f0u, 0xe28db010u, 0xe24dd008u, 0xe590301cu }, .list = 4, .name_at = 32, .by_place = true },
    { .at = 0xdcfa28u, .code = { 0xe92d4df0u, 0xe28db018u, 0xe5906024u, 0xe3a08000u }, .list = 36, .name_at = 268 },
};
static uint32_t name_of(const Finder *f, const char *it) { return *(const uint32_t *)(const void *)(it + f->name_at); }
static Named *named_row(const Finder *f, uint32_t name) {
    uint32_t i = name * 0x9e3779b1u >> 9;
    while (f->row[i &= f->rows - 1].place && f->row[i].name != name) i++;
    return &f->row[i];
}
static bool know_list(Finder *f, const char *owner, const List *l) {         // (they only grow at their end)
    size_t n = (size_t)(l->end - l->first);
    if (f->owner != owner || n < f->known || f->first != l->first[0] || l->first[f->known - 1] != f->last || 2 * n > f->rows) {
        uint32_t rows = 1024;
        while (rows < 4 * n) rows *= 2;
        if (rows > f->room) { free(f->row); f->row = malloc(rows * sizeof *f->row); f->room = f->row ? rows : 0; }
        f->owner = NULL;
        if (!f->row) return false;
        memset(f->row, 0, rows * sizeof *f->row);
        f->rows = rows;
        f->known = 0;
        f->owner = owner;
        f->first = l->first[0];
    }
    for (; f->known < n; f->known++) {
        uint32_t name = name_of(f, l->first[f->known]);
        Named *row = named_row(f, name);
        if (!row->place) *row = (Named){ name, (uint32_t)f->known + 1 };     // (of two the first is the one that is found)
    }
    f->last = l->first[n - 1];
    return true;
}
static void *by_name(Finder *f, char *owner, uintptr_t asked) {
    List *l = (List *)(void *)(owner + f->list), all = *l;
    uint32_t name = f->by_place ? *(const uint32_t *)asked : (uint32_t)asked;
    if (all.end - all.first < 64 || !pthread_equal(pthread_self(), g_loader) || !know_list(f, owner, l)) return f->original(owner, asked);
    const uint32_t place = named_row(f, name)->place;
    char *it = place ? all.first[place - 1] : NULL;
    if (it ? name_of(f, it) != name : town_saves()) return f->original(owner, asked);                        // (in play a no is worth a second look)
    l->first = &it;
    l->end = &it + (it != NULL);
    void *found = f->original(owner, asked);
    *l = all;
    return found;
}
static void *building_by_name(char *owner, uintptr_t name) { return by_name(&g_finders[0], owner, name); }
static void *character_by_name(char *owner, uintptr_t name) { return by_name(&g_finders[1], owner, name); }
static void *thing_by_name(char *owner, uintptr_t name) { return by_name(&g_finders[2], owner, name); }
static void *building_by_number(char *owner, uintptr_t number) { return by_name(&g_finders[3], owner, number); }
static void patch_finders(const SoModule *m) {
    static const ByName fn[4] = { building_by_name, character_by_name, thing_by_name, building_by_number };
    for (int i = 0; i < 4; i++) {
        Finder *f = &g_finders[i];
        if (memcmp((const void *)(m->base + f->at), f->code, sizeof f->code)) { LOGW("patch", "%#x is as slow as it was: the library is not the one it was written for", (unsigned)f->at); continue; }
        f->original = (ByName)so_hook_keep(m->base + f->at, (void *)fn[i]);
    }
}

void speed_apply(const SoModule *m) {
    if (!m) return;
    bool xml = xml_apply(m);
    int loops = patch_loops(m);
    // Its XML nodes come from pieces of 4 KB that it fills with zeros first, 160 MB in all. Each node is made ready when it is handed out,
    // so nobody sees the zeros.
    static const struct { uint32_t at, code[2]; } zeros[2] = { { 0xc02200u, { 0xe1a05000u, 0xeb362c29u } }, { 0xc05048u, { 0xe1a05000u, 0xeb362097u } } };
    const uint32_t nothing = 0xe320f000u;
    for (int i = 0; i < 2; i++) {
        void *at = (void *)(m->base + zeros[i].at);
        if (!memcmp(at, zeros[i].code, 8)) { plat_code_write((char *)at + 4, &nothing, 4); plat_flush_code((char *)at + 4, 4); }
    }
    if (!patch_ids(m)) loops = 0;
    g_loader = pthread_self();
    patch_finders(m);
    patch_numbers(m);
    if (xml && loops) LOGI("patch", "faster reading of the scripts (%d loops)", loops);
    else LOGW("patch", "the scripts are read the slow way (%d loops): the library is not the one it was written for", loops);
}
