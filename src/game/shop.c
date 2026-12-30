// The lists of the store and the inventory.
//
// They are sorted by name. Each time two of them are compared, the game looks up both names in its table of texts, under a key that it first puts together with printf: in a town with
// much in store that was half of the time the menu took to open, a second on a Vita, and again each time something from the inventory was put down. Now each name is looked up
// once in a town, and a copy of it kept, as the game's table may let go of a text.
#include "shop.h"
#include "../core/log.h"
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct Item { const uintptr_t *functions; uint32_t a[8]; int number; } Item;                // what can be bought: a building, somebody, a decoration
typedef struct { Item *item; uint32_t a[3]; int place; } Offer;
typedef struct { uint32_t a[18]; int what; Offer *offer; } Entry;                                  // one in the list
_Static_assert(offsetof(Item, number) == 36 && offsetof(Offer, place) == 16 && offsetof(Entry, what) == 72, "the game's layout");
enum { NAME = 5, FIRST = 10, LAST = 12 };        // NAME: which of the item's functions; what: FIRST and LAST have their fixed places

enum { PLACES = 4096, LETTERS = 64 << 10 };
static struct { const Item *item; const char *name; } g_names[PLACES];
static int g_names_n;
static char g_letters[LETTERS];
static size_t g_letters_n;
static bool g_making;                            // a list is being made

void shop_forget(void) {
    memset(g_names, 0, sizeof g_names);
    g_names_n = 0;
    g_letters_n = 0;
}

static const char *name_of(Item *item) {
    uint32_t at = (uint32_t)(uintptr_t)item * 2654435761u >> 20;
    for (; g_names[at].item; at = (at + 1) % PLACES) if (g_names[at].item == item) return g_names[at].name;
    const char *name = ((const char *(*)(Item *))item->functions[NAME])(item);
    const size_t n = strlen(name) + 1;
    if (g_names_n == PLACES * 3 / 4 || n > LETTERS - g_letters_n) return name;                       // (full: as the game does it)
    g_names[at].item = item;
    g_names[at].name = memcpy(g_letters + g_letters_n, name, n);
    g_letters_n += n;
    g_names_n++;
    return g_names[at].name;
}

static int (*g_comes_first)(Entry *a, Entry *b);
static int comes_first(Entry *a, Entry *b) {     // the game's own order (0x731684)
    if (!g_making) return g_comes_first(a, b);
    if (a->what == FIRST) return 1;
    if (a->what == LAST || b->what == FIRST || b->what == LAST) return 0;
    if (a->what < 3 || a->what > 5 || b->what < 3 || b->what > 5) return g_comes_first(a, b);
    const int by = strcmp(name_of(b->offer->item), name_of(a->offer->item));
    if (by) return by > 0;
    const int n = a->offer->item->number, m = b->offer->item->number;
    return n != m ? n < m : a->offer->place < b->offer->place;
}

// The numbers of new things are counted kind after kind (checks.c), and for each kind the game wants the list to be there. It only looks whether something in it is chosen, and as
// nothing is, it made the whole list anew each time: nineteen times after every mission that began or ended, one in each frame, and that was a second or two of bad stutter on a
// Vita. While they are counted, a list that is still as it was made is left as it is.
enum { PATH = 24, PATHS = 24, KINDS = 108, FLAGS = 428, FLAGS_N = 17 };                            // where the player is in the store; begin and end of the list of kinds
typedef struct { const char *menu; char path[PATHS], kinds[8], flags[FLAGS_N]; } Made;
static Made g_made;
static bool g_counting;
static Made look_at(const char *menu) {
    Made m;
    memset(&m, 0, sizeof m);
    m.menu = menu;
    memcpy(m.path, menu + PATH, sizeof m.path);
    memcpy(m.kinds, menu + KINDS, sizeof m.kinds);
    memcpy(m.flags, menu + FLAGS, sizeof m.flags);
    return m;
}
void shop_counting(bool on, bool first) {
    g_counting = on;
    if (first) g_made.menu = NULL;
}

static void (*g_make_list)(void *menu);
static void make_list(void *menu) {
    if (g_counting && g_made.menu == menu) {
        const Made now = look_at(menu);
        if (!memcmp(&now, &g_made, sizeof now)) return;
    }
    const bool inside = g_making;
    g_making = true;
    g_make_list(menu);
    g_making = inside;
    if (!inside) g_made = look_at(menu);
}

static const struct { uint32_t at, code[4]; void *fn, *original; } g_places[] = {
    { 0x731684u, { 0xe92d4c70u, 0xe28db010u, 0xe1a05001u, 0xe1a01000u }, (void *)comes_first, &g_comes_first },
    { 0x66ba8cu, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd05cu, 0xe1a04000u }, (void *)make_list, &g_make_list },
};
void shop_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "the store's lists are sorted the slow way: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++) {
        void *original = so_hook_keep(m->base + g_places[i].at, g_places[i].fn);
        if (!original) { LOGW("patch", "the store's lists: no way to keep %#x", (unsigned)g_places[i].at); return; }
        memcpy(g_places[i].original, &original, sizeof original);
    }
    LOGI("patch", "the store's lists are sorted faster");
}
