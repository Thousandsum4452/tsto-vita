// The game's small memory blocks.
//
// The game's heap in a town is a million and a half blocks, nearly all under 100 bytes, and loading it asks for memory six
// million times and gives it back five million times. The C library does that with one lock, 8 bytes of its own per block and a
// good deal of looking around. Here blocks up to 256 bytes come from pages of 64 KB that hold only one size each: to take one is to take
// the first of a list, to give it back is to put it there. Blocks taken one after the other lie next to each other, which the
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
static bool too_much(size_t n) {                 // (all of the heap counts, ours too; it is asked again after every 256 KB)
    static size_t since = 1 << 30;
    static size_t used;
    if (__atomic_add_fetch(&since, n, __ATOMIC_RELAXED) > 256 << 10) { struct mallinfo2 m = mallinfo2(); used = m.uordblks + m.hblkhd; since = 0; }
    return used + since + n > (size_t)HEAP_LIMIT << 20;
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
    while (!p && spare_empty()) { p = memalign(align, n); if (!p) p = spare_take(n, align); }
    if (!p) p = plat_more_memory(n);
    static bool told;
    if (!p && !told) { told = true; spare_tell(left, sizeof left); LOGE("heap", "no memory left anywhere: %u KB wanted (%s)", (unsigned)(n >> 10), left); }
    return p;
}
// Every save of a big town makes it one text of 3 MB, twice, and doesn't look whether it got the memory. By then there may be enough, but
// no longer in one piece. So room for two is kept from the start (town.c), and nothing smaller gets in there.
enum { ROOMS = 2, FOR_ROOMS = (1 << 20) + 1 };
static struct { uint8_t *at; uint32_t taken; } g_room[ROOMS];
static size_t g_room_size;
static void *room_take(size_t n) {
    if (n < FOR_ROOMS || n > g_room_size) return NULL;
    for (int i = 0; i < ROOMS; i++) if (g_room[i].at && !__atomic_exchange_n(&g_room[i].taken, 1, __ATOMIC_ACQUIRE)) return g_room[i].at;
    return NULL;
}
static bool is_room(const void *p) { return g_room_size && p && (p == g_room[0].at || p == g_room[1].at); }
static bool room_give(void *p) {
    if (!is_room(p)) return false;
    for (int i = 0; i < ROOMS; i++) if (p == g_room[i].at) __atomic_store_n(&g_room[i].taken, 0, __ATOMIC_RELEASE);
    return true;
}

static void *big(size_t n, size_t align) {       // align 0: malloc's
    if (n >= FOR_ROOMS && align <= 16) { void *r = room_take(n); if (r) return r; }
    void *p = g_full && n >= BIG ? spare_take(n, align ? align : 16) : NULL;
    if (!p) p = align ? memalign(align, n) : malloc(n);
    return p ? p : borrow(n, align ? align : 16);
}
static void give_big(void *p) { if (room_give(p)) return; if (p && spare_size(p)) spare_give(p); else if (!p || !plat_give_memory(p)) free(p); }
bool heap_is_full(void) { return g_full; }
void *heap_take(size_t n) { return big(n, 0); }
void heap_give(void *p) { give_big(p); }
void heap_keep_room(size_t n) {
    if (g_room_size) return;
    for (int i = 0; i < ROOMS; i++) g_room[i].at = big(n, 0);
    __atomic_store_n(&g_room_size, n, __ATOMIC_RELEASE);
}

static size_t other_size(void *p) { const size_t s = is_room(p) ? g_room_size : spare_size(p); return s ? s : plat_memory_size(p); }     // 0: it is the C library's

typedef struct Free { struct Free *next; } Free;

static uint8_t g_size_of_page[1 << (32 - PAGE_BITS)];                        // by address: 0 not ours, else its blocks' size / 8
static Free *g_free[SIZES + 1];
static uint8_t *g_fresh[SIZES + 1], *g_fresh_end[SIZES + 1];                 // the part of the newest page not handed out yet
static uint8_t *g_pages, *g_pages_end;
static uint32_t g_taken;
static Free *g_hung_up;                          // given back while the lists were taken

static inline bool take(void) { return !__atomic_exchange_n(&g_taken, 1, __ATOMIC_ACQUIRE); }
static inline void leave(void) { __atomic_store_n(&g_taken, 0, __ATOMIC_RELEASE); }
static inline unsigned size_at(const void *p) { return g_size_of_page[(uintptr_t)p >> PAGE_BITS]; }

static void put_away(void) {                     // what is hung up goes to its list
    for (Free *f = __atomic_exchange_n(&g_hung_up, NULL, __ATOMIC_ACQUIRE), *next; f; f = next) {
        unsigned k = size_at(f);
        next = f->next;
        f->next = g_free[k];
        g_free[k] = f;
    }
}

static bool new_page(unsigned k) {
#ifdef NO_SMALL_HEAP                             // (the bench's checking allocator wants to see every block)
    return false;
#endif
    if (g_pages == g_pages_end) {
        uint8_t *p = big(PAGES_AT_ONCE * PAGE, PAGE);
        if (!p) return false;
        g_pages = p;
        g_pages_end = p + PAGES_AT_ONCE * PAGE;
    }
    g_fresh[k] = g_pages;
    g_fresh_end[k] = g_pages + PAGE / (k * STEP) * (k * STEP);
    __atomic_store_n(&g_size_of_page[(uintptr_t)g_pages >> PAGE_BITS], (uint8_t)k, __ATOMIC_RELEASE);
    g_pages += PAGE;
    return true;
}

static void *small(size_t n) {                   // NULL: ask the C library
    unsigned k = n ? (unsigned)(n + STEP - 1) / STEP : 1;
    if (!take()) return NULL;
    if (__atomic_load_n(&g_hung_up, __ATOMIC_RELAXED)) put_away();
    void *p = g_free[k];
    if (p) g_free[k] = ((Free *)p)->next;
    else if (g_fresh[k] != g_fresh_end[k] || new_page(k)) { p = g_fresh[k]; g_fresh[k] += k * STEP; }
    leave();
    return p;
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
        f->next = g_free[k];
        g_free[k] = f;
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
