// The game's small memory blocks.
//
// The game's heap in a town is a million and a half blocks, nearly all under 100 bytes, and loading it asks for memory six
// million times and gives it back five million times. The C library does that with one lock, 8 bytes of its own per block and a
// good deal of looking around. Here blocks up to 256 bytes come from pages of 64 KB that hold only one size each: to take one is to take
// the first of the page's list, to give it back is to put it there. Blocks taken one after the other lie next to each other, which the
// Vita's small cache likes. Everything bigger goes to the C library, and so does the rest when there is no room for a page.
//
// Nobody ever waits here. When another thread is at the lists, a new block comes from the C library, and one that is given back is hung up
// for the next who has them.
//
// When the C library has nothing left, the graphics lend some (spare.c). Without it the game ends with std::bad_alloc.
#include "bionic.h"
#include "spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <malloc.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum {
    STEP = 8, MOST = 256, SIZES = MOST / STEP,   // 8, 16, 24 ... 256 bytes
    PAGE_BITS = 16, PAGE = 1 << PAGE_BITS,
    PAGES_AT_ONCE = 16,                          // asked from the C library together
};
#ifdef HEAP_LIMIT                                // the bench: as if the heap had only so many MB for the game
static size_t g_used;
static bool too_much(size_t n) {                 // (all of the heap counts, ours too; it is asked again after every 256 KB)
    static size_t since = 1 << 30;
    if (__atomic_add_fetch(&since, n, __ATOMIC_RELAXED) > 256 << 10) { struct mallinfo2 m = mallinfo2(); g_used = m.uordblks + m.hblkhd; since = 0; }
    return g_used + since + n > (size_t)HEAP_LIMIT << 20;
}
static void *lim_malloc(size_t n) { return too_much(n) ? NULL : malloc(n); }
static void *lim_calloc(size_t k, size_t n) { return too_much(k * n) ? NULL : calloc(k, n); }
static void *lim_memalign(size_t a, size_t n) { return too_much(n) ? NULL : memalign(a, n); }
static void *lim_realloc(void *p, size_t n) { return n > malloc_usable_size(p) && too_much(n) ? NULL : realloc(p, n); }
#define malloc lim_malloc
#define calloc lim_calloc
#define memalign lim_memalign
#define realloc lim_realloc
#endif

// ---- when the C library has nothing left ----------------------------------------------------------------------------------
static void *all_rooms_take(size_t n), *wait_for_a_room(size_t n, size_t align);
static bool g_full;                              // it happened: from now on big blocks are asked for there first, so that a little is left here
enum { BIG = 32 * 1024 };
static void *borrow(size_t n, size_t align) {
    void *p = spare_take(n, align);
    char left[160];
    if (!g_full && n >= BIG) {
        g_full = true;
        spare_tell(left, sizeof left);
        LOGW("heap", "the heap is full (%u KB wanted): the graphics lend some of their memory (%s)", (unsigned)(n >> 10), left);
    }
    if (!p) p = align <= 16 ? all_rooms_take(n) : NULL;
    while (!p && spare_empty()) { p = memalign(align, n); if (!p) p = spare_take(n, align); }
    if (!p) p = plat_more_memory(n);
    if (!p && align <= 16) p = wait_for_a_room(n, align);
    static bool told;
    if (!p && !told) { told = true; spare_tell(left, sizeof left); LOGE("heap", "no memory left anywhere: %u KB wanted (%s)", (unsigned)(n >> 10), left); }
    return p;
}
// Every save of a big town makes it one text of 3 MB, two or three of them at a time, and the game doesn't look whether it got the memory. There may be enough by then, but
// no longer in one piece. So room for some is kept from the start (town.c), in what the graphics lend, and only something as big as the town gets in there.
// (0.3.2 to 0.4.4: whatever was over 1 MB did. While the town loads two pictures of 1.4 MB moved in and stayed, so no save ever had a room:
// "2668 KB straight from the system" in every log, and std::bad_alloc in a save after ten minutes.)
// Two saves at once want five or six of them: the START menu's donuts are saved at once, and the menu closes, which is a time to save as well (up to 0.4.5). saves.c no longer
// begins one while a room is in use. What the game saves for a reason of its own may still come on top: then the fourth room is there, and after that whoever wants
// one waits until another is given back, which takes a second or two. (The game doesn't look whether it got its memory: without waiting that is the end.)
enum { ROOMS = 4, WAIT_MS = 15000, LOOK_MS = 10 };
static struct { uint8_t *at; uint32_t taken; } g_room[ROOMS];
static size_t g_room_size;                       // the town's, and a sixth more
// They lie side by side when there is room for that, and are one then for something larger: on the way to the friends' map the game wants 8 MB in one piece for the picture
// of the loading screen, while the whole town is still there. Nothing is saved at that time.
static uint8_t *g_rooms;                         // where all of them begin, if they do lie side by side
static size_t g_as_one;                          // so many bytes are taken as one
static void *room_take(size_t n) {
    if (n > g_room_size || n < g_room_size / 4 * 3) return NULL;
    for (int i = 0; i < ROOMS; i++) if (g_room[i].at && !__atomic_exchange_n(&g_room[i].taken, 1, __ATOMIC_ACQUIRE)) return g_room[i].at;
    return NULL;
}
static void *all_rooms_take(size_t n) {
    if (!g_rooms || !g_room_size || n <= g_room_size || n > ROOMS * g_room_size) return NULL;
    int k = 0;
    while (k < ROOMS && !__atomic_exchange_n(&g_room[k].taken, 1, __ATOMIC_ACQUIRE)) k++;
    if (k == ROOMS) { __atomic_store_n(&g_as_one, ROOMS * g_room_size, __ATOMIC_RELEASE); return g_rooms; }
    while (k--) __atomic_store_n(&g_room[k].taken, 0, __ATOMIC_RELEASE);     // (a save is being made)
    return NULL;
}
static bool is_room(const void *p) {
    if (g_room_size && p) for (int i = 0; i < ROOMS; i++) if (p == g_room[i].at) return true;
    return false;
}
int heap_rooms_in_use(void) {
    int n = 0;
    for (int i = 0; i < ROOMS; i++) n += g_room_size && __atomic_load_n(&g_room[i].taken, __ATOMIC_RELAXED);
    return n;
}
static void *wait_for_a_room(size_t n, size_t align) {
    if (n > g_room_size || n < BIG || !heap_rooms_in_use()) return NULL;     // (also what is only a part of a save so far: that text grows step by step)
    void *p = NULL;
    const uint64_t from = plat_ms();
    while (!p && heap_rooms_in_use() && plat_ms() - from < WAIT_MS) {
        plat_sleep_ms(LOOK_MS);
        for (int i = 0; i < ROOMS && !p; i++) if (g_room[i].at && !__atomic_exchange_n(&g_room[i].taken, 1, __ATOMIC_ACQUIRE)) p = g_room[i].at;
        if (!p) p = memalign(align, n);
        if (!p) p = spare_take(n, align);
    }
    LOGW("heap", "%u KB for a save: %s after %u ms", (unsigned)(n >> 10), p ? "there was room" : "there was no room", (unsigned)(plat_ms() - from));
    return p;
}
static bool room_give(void *p) {
    if (!is_room(p)) return false;
    const bool all = p == g_rooms && __atomic_exchange_n(&g_as_one, 0, __ATOMIC_ACQ_REL);
    for (int i = 0; i < ROOMS; i++) if (all || p == g_room[i].at) __atomic_store_n(&g_room[i].taken, 0, __ATOMIC_RELEASE);
    return true;
}

// Is there so much in the C library's heap that a big block can go there, and some is left for all the rest? (It is asked again after every MB: that takes half a millisecond.)
static size_t left_now(void) {
#ifdef HEAP_LIMIT
    const size_t all = (size_t)HEAP_LIMIT << 20;
    return all > g_used ? all - g_used : 0;
#elif defined(__GLIBC__)
    return mallinfo2().fordblks;
#else
    return (size_t)mallinfo().fordblks;
#endif
}
size_t heap_left(void) {
    enum { AGAIN_MS = 2000 };
    static size_t left;
    static uint64_t next;
    const uint64_t now = plat_ms();
    if (now >= __atomic_load_n(&next, __ATOMIC_RELAXED)) {
        __atomic_store_n(&next, now + AGAIN_MS, __ATOMIC_RELAXED);
        __atomic_store_n(&left, left_now(), __ATOMIC_RELAXED);
    }
    return __atomic_load_n(&left, __ATOMIC_RELAXED);
}
static bool heap_has(size_t n) {
    enum { STAYS = 14 << 20, AGAIN = 1 << 20 };
    static size_t left, since = AGAIN;
    if (__atomic_add_fetch(&since, n, __ATOMIC_RELAXED) > AGAIN) {
        __atomic_store_n(&left, left_now(), __ATOMIC_RELAXED);
        __atomic_store_n(&since, n, __ATOMIC_RELAXED);
    }
    return __atomic_load_n(&left, __ATOMIC_RELAXED) > __atomic_load_n(&since, __ATOMIC_RELAXED) + STAYS;
}
// Once the heap has been full, big blocks go beside it first. But not to where the processor reads slowly as long as there is room elsewhere: while a town opens the heap is
// at its fullest, and afterwards 20 MB of it are free again. Up to 0.4.5 they stayed empty, and whatever the game read from then on, how buildings and people move for one,
// went to the slow memory: 12 to 20 MB of it after half an hour, and the town's turn took two and three times as long as at the start.
static void *beside(size_t n, size_t align) {
    void *p = spare_take_fast(n, align);
    if (!p && heap_has(n)) p = memalign(align, n);
    return p ? p : spare_take(n, align);
}
void *heap_take_spare(size_t n) { return heap_has(n) ? malloc(n) : NULL; }
static void *no_room(size_t n, size_t align) {   // align 0: malloc's
    void *p = g_full && n >= BIG ? beside(n, align ? align : 16) : NULL;
    if (!p) p = align ? memalign(align, n) : malloc(n);
    return p ? p : borrow(n, align ? align : 16);
}
static void *big(size_t n, size_t align) {
    void *r = g_room_size && align <= 16 ? room_take(n) : NULL;
    return r ? r : no_room(n, align);
}
static void give_big(void *p) { if (room_give(p)) return; if (p && spare_size(p)) spare_give(p); else if (!p || !plat_give_memory(p)) free(p); }
bool heap_is_full(void) { return g_full; }
void *heap_take(size_t n) { return big(n, 0); }
// For something of ours that stays and that we can do without: NULL when there is none to spare. It must not get one of the rooms for the saves, or that would be gone for good
void *heap_take_to_keep(size_t n) {
    void *p = g_full && n >= BIG ? beside(n, 16) : malloc(n);
    return p || g_full ? p : spare_take(n, 16);
}
void heap_give(void *p) { give_big(p); }
void heap_keep_room(size_t n) {
    if (g_room_size) return;
    n = (n + 4095) & ~(size_t)4095;
    g_rooms = spare_take(ROOMS * n, 16);
    for (int i = 0; i < ROOMS; i++) { uint8_t *p = g_rooms ? g_rooms + (size_t)i * n : spare_take(n, 16); g_room[i].at = p ? p : big(n, 0); }
    __atomic_store_n(&g_room_size, n, __ATOMIC_RELEASE);
}

static size_t other_size(void *p) { const size_t s = is_room(p) ? p == g_rooms && g_as_one ? g_as_one : g_room_size : spare_size(p); return s ? s : plat_memory_size(p); }     // 0: it is the C library's

typedef struct Free { struct Free *next; } Free;
// A page has blocks of one size, and at its end how it stands. The pages of a size that still have room are in a list; one that gets room again comes
// first, since it is the fullest. One that is empty can become a page of any size, and when all pages that were asked for together are empty,
// the C library gets them back. (Up to 0.4.4 a page kept its size for good: 9 MB lay empty once the biggest town was open.)
typedef struct Page { struct Page *next, *prev; Free *free; uint16_t used, fresh; } Page;                    // fresh: blocks from there on were never handed out
enum { ROOM = PAGE - (int)sizeof(Page), EMPTY_KEPT = 2 * PAGES_AT_ONCE };

static uint8_t g_size_of_page[1 << (32 - PAGE_BITS)];                        // by address: 0 not ours (or empty), else its blocks' size / 8
static uint8_t g_which[1 << (32 - PAGE_BITS)];                               // 1 + which of those that were asked for together
static Page *g_with_room[SIZES + 1], *g_empty;
static unsigned g_pages, g_empties;
static size_t g_in_use;
static uint32_t g_taken;
static Free *g_hung_up;                          // given back while the lists were taken

static inline bool take(void) { return !__atomic_exchange_n(&g_taken, 1, __ATOMIC_ACQUIRE); }
static inline void leave(void) { __atomic_store_n(&g_taken, 0, __ATOMIC_RELEASE); }
static inline unsigned number_of(const void *p) { return (uintptr_t)p >> PAGE_BITS; }
static inline unsigned size_at(const void *p) { return g_size_of_page[number_of(p)]; }
static inline uint8_t *start_of(void *p) { return (uint8_t *)((uintptr_t)p & ~(uintptr_t)(PAGE - 1)); }
static inline Page *page_of(void *p) { return (Page *)(void *)(start_of(p) + ROOM); }
static inline unsigned blocks_in(unsigned k) { return ROOM / (k * STEP); }

static inline void link_page(Page **list, Page *x) {
    x->prev = NULL;
    x->next = *list;
    if (x->next) x->next->prev = x;
    *list = x;
}
static inline void unlink_page(Page **list, Page *x) {
    if (x->prev) x->prev->next = x->next; else *list = x->next;
    if (x->next) x->next->prev = x->prev;
}

static bool more_pages(void) {
    uint8_t *p = big(PAGES_AT_ONCE * PAGE, PAGE);
    if (!p) return false;
    for (int i = PAGES_AT_ONCE; i-- > 0; ) {
        g_which[number_of(p + i * PAGE)] = (uint8_t)(i + 1);
        link_page(&g_empty, page_of(p + i * PAGE));
    }
    g_pages += PAGES_AT_ONCE;
    g_empties += PAGES_AT_ONCE;
    return true;
}
static void page_is_empty(Page *x) {
    g_size_of_page[number_of(x)] = 0;
    link_page(&g_empty, x);
    if (++g_empties < EMPTY_KEPT + PAGES_AT_ONCE) return;
    uint8_t *first = start_of(x) - (g_which[number_of(x)] - 1) * PAGE;
    for (int i = 0; i < PAGES_AT_ONCE; i++) if (size_at(first + i * PAGE)) return;
    for (int i = 0; i < PAGES_AT_ONCE; i++) {
        unlink_page(&g_empty, page_of(first + i * PAGE));
        g_which[number_of(first + i * PAGE)] = 0;
    }
    g_pages -= PAGES_AT_ONCE;
    g_empties -= PAGES_AT_ONCE;
    give_big(first);
}
static bool new_page(unsigned k) {
#ifdef NO_SMALL_HEAP                             // (the bench's checking allocator wants to see every block)
    return false;
#endif
    if (!g_empty && !more_pages()) return false;
    Page *x = g_empty;
    unlink_page(&g_empty, x);
    g_empties--;
    x->free = NULL;
    x->used = x->fresh = 0;
    link_page(&g_with_room[k], x);
    __atomic_store_n(&g_size_of_page[number_of(x)], (uint8_t)k, __ATOMIC_RELEASE);
    return true;
}
static void put_back(Free *f) {
    const unsigned k = size_at(f);
    Page *x = page_of(f);
    if (x->used == blocks_in(k)) link_page(&g_with_room[k], x);
    f->next = x->free;
    x->free = f;
    g_in_use -= k * STEP;
    if (--x->used == 0 && (x->next || x->prev)) {                             // (the only one of its size with room stays)
        unlink_page(&g_with_room[k], x);
        page_is_empty(x);
    }
}
static void put_away(void) {                     // what is hung up goes to its page
    for (Free *f = __atomic_exchange_n(&g_hung_up, NULL, __ATOMIC_ACQUIRE), *next; f; f = next) {
        next = f->next;
        put_back(f);
    }
}

static void *small(size_t n) {                   // NULL: ask the C library
    unsigned k = n ? (unsigned)(n + STEP - 1) / STEP : 1;
    if (!take()) return NULL;
    if (__atomic_load_n(&g_hung_up, __ATOMIC_RELAXED)) put_away();
    void *p = NULL;
    if (g_with_room[k] || new_page(k)) {
        Page *x = g_with_room[k];
        p = x->free;
        if (p) x->free = x->free->next;
        else p = start_of(x) + k * STEP * x->fresh++;
        g_in_use += k * STEP;
        if (++x->used == blocks_in(k)) unlink_page(&g_with_room[k], x);
    }
    leave();
    return p;
}
HeapPages heap_pages(void) {                     // (only for the log: nobody is made to wait for it)
    return (HeapPages){ .pages_kb = g_pages * (PAGE >> 10), .empty_kb = g_empties * (PAGE >> 10), .in_use_kb = (unsigned)(g_in_use >> 10) };
}

static void *bx_malloc(size_t n) {
    void *p = n <= MOST ? small(n) : NULL;
    return p ? p : big(n, 0);
}

static void *bx_calloc(size_t count, size_t each) {
    size_t n;
    if (__builtin_mul_overflow(count, each, &n)) return NULL;
    uint64_t *p = n <= MOST ? small(n) : NULL;
    if (!p) {
        if (!g_full && (p = calloc(1, n))) return p;
        return (p = big(n, 0)) ? memset(p, 0, n) : NULL;
    }
    for (size_t i = 0; i < (n + 7) / 8; i++) p[i] = 0;
    return p;
}

static void bx_free(void *p) {
    unsigned k = size_at(p);
    if (!k) { give_big(p); return; }
    Free *f = p;
    if (take()) {
        put_back(f);
        leave();
        return;
    }
    f->next = __atomic_load_n(&g_hung_up, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(&g_hung_up, &f->next, f, true, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {}
}

static void *bx_realloc(void *p, size_t n) {
    if (!p) return bx_malloc(n);
    unsigned k = size_at(p);
    if (!n) { bx_free(p); return NULL; }
    size_t had = k ? k * STEP : other_size(p);
    if (!had) {
        void *same = realloc(p, n);
        if (same) return same;
        had = malloc_usable_size(p);
    }
    if (n <= had && n > had / 2) return p;
    void *q = bx_malloc(n);
    if (!q) return NULL;
    memcpy(q, p, n < had ? n : had);
    bx_free(p);
    return q;
}

size_t bionic_block_size(void *p) { unsigned k = size_at(p); size_t s = k ? k * STEP : p ? other_size(p) : 0; return s ? s : p ? malloc_usable_size(p) : 0; }

static void *bx_memalign(size_t align, size_t n) { return big(n, align < 8 ? 8 : align); }

const SymEntry g_bionic_heap_syms[] = {
    SYM_AS("malloc", bx_malloc), SYM_AS("calloc", bx_calloc), SYM_AS("realloc", bx_realloc), SYM_AS("free", bx_free), SYM_AS("memalign", bx_memalign),
    SYM_END
};
