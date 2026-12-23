// A checking allocator for the bench (bench/run.sh with GUARD=1): it finds writes past the end of a block and into a
// block that was freed, and says who made the block and who freed it. Linked with --wrap, so the game's blocks and
// our own both come from here. What it finds goes to run.out, in lines that begin with GUARD.
//
// It found what made about one start in a hundred crash or hang up to 0.2.3 (src/game/patches.c, "threads whose
// object is deleted a moment too early"). Faults like that one depend on timing: use it with TIMES=100.
//
// Asked by the remote control ("holds", bench/control.c) it also says who holds the memory.
//
// A block has a head (who made it, who freed it) and at least 16 bytes of 0xA5 after it; a freed one is filled with
// 0xDD and kept aside for a while. Both are looked at when a block is freed or used again, and all of them at the end.
#include "../src/loader/so_loader.h"
#include "../src/platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>

enum { TAIL = 16, CALLERS = 8, CLASSES = 112, LIVE = 0x4c495645, FREED = 0x46524545 };
enum { FILL_NEW = 0xCD, FILL_TAIL = 0xA5, FILL_FREED = 0xDD, TAIL_LOOK = 256 };
#define KEEP_BLOCKS 60000                        // freed blocks kept aside, at most
#define KEEP_BYTES (48u << 20)
// Below 2 GB (the game compares addresses as signed numbers) and away from its libraries at 0x60000000. The second when the first is full
static const struct { uint32_t at, size; } g_areas[2] = { { 0x10000000u, 700u << 20 }, { 0x68000000u, 380u << 20 } };

typedef struct Block {
    uint32_t state, size, size_class, number;
    struct Block *next, *prev;                   // in g_live or g_freed; next also in the free lists
    uint32_t made_by[CALLERS], freed_by[CALLERS];
    uint32_t made_on, freed_on;                  // threads
} Block;                                         // 96 bytes: what follows is 16-byte aligned

static int g_nareas;
static uint8_t *g_area_top, *g_area_end;
static Block g_live = { .next = &g_live, .prev = &g_live }, g_freed = { .next = &g_freed, .prev = &g_freed };
static Block *g_free[CLASSES];
static unsigned g_nfreed, g_number, g_told;
static size_t g_freed_bytes;
static pthread_mutex_t g_mtx = PTHREAD_MUTEX_INITIALIZER;
_Static_assert(sizeof(Block) % 16 == 0, "blocks are 16-byte aligned");

void *__real_realloc(void *p, size_t n);
void *__real_memalign(size_t align, size_t n);
void __real_free(void *p);

// ---- who called ------------------------------------------------------------------------------------------------
// The caller, then up the stack along the frame pointers (r11) the game's ARM code keeps
static void callers(uint32_t *out, uint32_t caller, uint32_t frame) {
    uint32_t here = (uint32_t)(uintptr_t)&frame;
    memset(out, 0, CALLERS * sizeof *out);
    out[0] = caller;
    for (int k = 1; k < CALLERS && frame > here && frame < here + 0x20000 && !(frame & 3); k++) {
        const uint32_t *f = (const uint32_t *)(uintptr_t)frame;
        out[k] = f[1];
        if (f[0] <= frame) break;
        frame = f[0];
    }
}
#define CALLER uint32_t frame; __asm__ volatile("mov %0, r11" : "=r"(frame)); uint32_t caller = (uint32_t)(uintptr_t)__builtin_return_address(0)

static void print_callers(const char *what, uint32_t thread, const uint32_t *c) {
    char where[80];
    fprintf(stderr, "  %s on thread %u by", what, thread);
    for (int k = 0; k < CALLERS && c[k]; k++) fprintf(stderr, " %s", so_describe(c[k], where, sizeof where));
    fputc('\n', stderr);
}

static uint8_t *data_of(Block *b) { return (uint8_t *)(b + 1); }

static void tell(Block *b, const char *what, size_t at) {
    if (g_told++ >= 20) return;
    fprintf(stderr, "GUARD %s: block %u of %u bytes, at byte %zu:", what, b->number, b->size, at);
    for (size_t i = at & ~(size_t)3; i < (at & ~(size_t)3) + 16; i++) fprintf(stderr, " %02x", data_of(b)[i]);
    fputc('\n', stderr);
    print_callers("made", b->made_on, b->made_by);
    if (b->state == FREED) print_callers("freed", b->freed_on, b->freed_by);
}

// ---- looking at blocks (with g_mtx held) ---------------------------------------------------------------------------
static size_t class_size(int c) { return (size_t)(4 + (c & 3)) << (c / 4 + 4); }     // 64 80 96 112 128 160 ...
static int class_of(size_t n) { int c = 0; while (c < CLASSES && class_size(c) < n) c++; return c; }

static size_t tail_end(const Block *b) {         // where the 0xA5 that is looked at ends
    size_t room = class_size((int)b->size_class) - sizeof *b, most = (size_t)b->size + TAIL_LOOK;
    return room < most ? room : most;
}

static void look_at_live(Block *b) {
    uint8_t *d = data_of(b);
    for (size_t i = b->size; i < tail_end(b); i++) {
        if (d[i] == FILL_TAIL) continue;
        tell(b, "written past its end", i);
        memset(d + b->size, FILL_TAIL, tail_end(b) - b->size);
        return;
    }
}

static void look_at_freed(Block *b) {
    uint8_t *d = data_of(b);
    for (size_t i = 0; i < b->size; i++) {
        if (d[i] == FILL_FREED) continue;
        tell(b, "written after it was freed", i);
        memset(d, FILL_FREED, b->size);
        return;
    }
}

static void put_in(Block *list, Block *b) { b->next = list->next; b->prev = list; list->next->prev = b; list->next = b; }
static void take_out(Block *b) { b->next->prev = b->prev; b->prev->next = b->next; }

__attribute__((destructor)) static void look_at_all(void) {
    pthread_mutex_lock(&g_mtx);
    for (Block *b = g_live.next; b != &g_live; b = b->next) look_at_live(b);
    for (Block *b = g_freed.next; b != &g_freed; b = b->next) look_at_freed(b);
    fprintf(stderr, "guard: %u findings in %u blocks\n", g_told, g_number);
    pthread_mutex_unlock(&g_mtx);
}

// ---- making and freeing --------------------------------------------------------------------------------------------------
static bool from_here(const void *p) {
    for (int i = 0; i < g_nareas; i++) if ((uint32_t)(uintptr_t)p - g_areas[i].at < g_areas[i].size) return true;
    return false;
}
static uint8_t *room_for(size_t n) {
    if ((size_t)(g_area_end - g_area_top) < n) {
        if (g_nareas == 2) return NULL;
        void *want = (void *)(uintptr_t)g_areas[g_nareas].at, *got = mmap(want, g_areas[g_nareas].size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (got != want) { fprintf(stderr, "guard: no memory for the blocks\n"); _Exit(3); }
        g_area_top = got;
        g_area_end = g_area_top + g_areas[g_nareas++].size;
        if (g_nareas == 2) fprintf(stderr, "guard: more than %u MB, on to the second area\n", g_areas[0].size >> 20);
    }
    uint8_t *p = g_area_top;
    g_area_top += n;
    return p;
}

static void *make(size_t n, uint32_t caller, uint32_t frame) {
    int c = class_of(sizeof(Block) + n + TAIL);
    pthread_mutex_lock(&g_mtx);
    Block *b = c < CLASSES ? g_free[c] : NULL;
    if (b) g_free[c] = b->next;
    else if (c < CLASSES) b = (Block *)(void *)room_for(class_size(c));
    if (b) {
        *b = (Block){ .state = LIVE, .size = (uint32_t)n, .size_class = (uint32_t)c, .number = ++g_number, .made_on = plat_thread_id() };
        callers(b->made_by, caller, frame);
        memset(data_of(b), FILL_NEW, n);
        memset(data_of(b) + n, FILL_TAIL, tail_end(b) - n);
        put_in(&g_live, b);
    }
    pthread_mutex_unlock(&g_mtx);
    return b ? data_of(b) : NULL;
}

static void give_back(void *p, uint32_t caller, uint32_t frame) {
    Block *b = (Block *)p - 1;
    pthread_mutex_lock(&g_mtx);
    if (b->state != LIVE) {
        uint32_t now[CALLERS];
        callers(now, caller, frame);
        if (b->state == FREED) tell(b, "freed twice", 0);
        else fprintf(stderr, "GUARD something freed that is not a block: %p\n", p);
        print_callers("now", plat_thread_id(), now);
        pthread_mutex_unlock(&g_mtx);
        return;
    }
    look_at_live(b);
    take_out(b);
    b->state = FREED;
    b->freed_on = plat_thread_id();
    callers(b->freed_by, caller, frame);
    memset(p, FILL_FREED, b->size);
    put_in(&g_freed, b);
    g_nfreed++;
    g_freed_bytes += b->size;
    while (g_nfreed > KEEP_BLOCKS || g_freed_bytes > KEEP_BYTES) {     // the oldest can be used again
        Block *old = g_freed.prev;
        look_at_freed(old);
        take_out(old);
        g_nfreed--;
        g_freed_bytes -= old->size;
        old->state = 0;
        old->next = g_free[old->size_class];
        g_free[old->size_class] = old;
    }
    pthread_mutex_unlock(&g_mtx);
}

// Who holds the memory now? (bench/control.sh "holds"): the blocks in use, put together by who asked for them, the most first.
typedef struct { uint32_t by[CALLERS], blocks, bytes; } Holder;
static int more_first(const void *a, const void *b) {
    uint32_t x = ((const Holder *)a)->bytes, y = ((const Holder *)b)->bytes;
    return x < y ? 1 : x > y ? -1 : 0;
}
void guard_holds(void) {
    enum { MOST = 1 << 16, LINES = 200 };
    Holder *t = mmap(NULL, MOST * sizeof *t, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (t == MAP_FAILED) return;
    uint32_t blocks = 0, bytes = 0, found = 0, left_out = 0;
    pthread_mutex_lock(&g_mtx);
    for (Block *b = g_live.next; b != &g_live; b = b->next) {
        uint32_t h = 2166136261u, i;
        for (int k = 0; k < CALLERS; k++) h = (h ^ b->made_by[k]) * 16777619u;
        blocks++;
        bytes += b->size;
        if (found == MOST / 2) { left_out += b->size; continue; }
        for (i = h % MOST; t[i].blocks && memcmp(t[i].by, b->made_by, sizeof t[i].by); i = (i + 1) % MOST) {}
        if (!t[i].blocks) { memcpy(t[i].by, b->made_by, sizeof t[i].by); found++; }
        t[i].blocks++;
        t[i].bytes += b->size;
    }
    pthread_mutex_unlock(&g_mtx);
    qsort(t, MOST, sizeof *t, more_first);
    fprintf(stderr, "HOLDS %u KB in %u blocks, asked for in %u ways (%u KB more not looked at)\n", bytes >> 10, blocks, found, left_out >> 10);
    for (int i = 0; i < LINES && t[i].blocks; i++) {
        char where[80];
        fprintf(stderr, "HOLDS %6u KB %7u blocks:", t[i].bytes >> 10, t[i].blocks);
        for (int k = 0; k < CALLERS && t[i].by[k]; k++) fprintf(stderr, " %s", so_describe(t[i].by[k], where, sizeof where));
        fputc('\n', stderr);
    }
    munmap(t, MOST * sizeof *t);
}

void *__wrap_malloc(size_t n) { CALLER; return make(n, caller, frame); }
void *__wrap_calloc(size_t a, size_t b) {
    CALLER;
    void *p = make(a * b, caller, frame);
    if (p) memset(p, 0, a * b);
    return p;
}
void *__wrap_memalign(size_t align, size_t n) { CALLER; return align <= 16 ? make(n, caller, frame) : __real_memalign(align, n); }
char *__wrap_strdup(const char *s) {
    CALLER;
    size_t n = strlen(s) + 1;
    char *p = make(n, caller, frame);
    return p ? memcpy(p, s, n) : NULL;
}
void __wrap_free(void *p) {
    CALLER;
    if (!p) return;
    if (from_here(p)) give_back(p, caller, frame); else __real_free(p);     // (the C library's own blocks)
}
void *__wrap_realloc(void *p, size_t n) {
    CALLER;
    if (p && !from_here(p)) return __real_realloc(p, n);
    void *q = n || !p ? make(n, caller, frame) : NULL;
    if (p && q) memcpy(q, p, ((Block *)p - 1)->size < n ? ((Block *)p - 1)->size : n);
    if (p && (q || !n)) give_back(p, caller, frame);
    return q;
}
