// Memory the graphics have to spare.
//
// The C heap has a fixed size and is taken before anything else; the graphics get the rest (platform/memory.h). While a town opens the heap is at
// its fullest, and the graphics have some 60 MB nobody uses yet. With 0.3.0 the biggest town ended there: the heap was full,
// std::bad_alloc, with 60 MB free next to it. So what only lasts for the loading goes there (content/ready.c), and when the
// heap is full the game gets its memory from there as well (heap.c). It is slower to read, since the processor's cache leaves it out.
#include "spare.h"
#include <pthread.h>
#include <string.h>

static Spare g_spare;
static unsigned g_blocks;                        // so many are in use: nobody has to ask while there are none
void spare_provide(Spare s) { g_spare = s; }

void *spare_take(size_t n, size_t align) {
    void *p = g_spare.take ? g_spare.take(n, align) : NULL;
    if (p) __atomic_add_fetch(&g_blocks, 1, __ATOMIC_RELAXED);
    return p;
}
void *spare_take_fast(size_t n, size_t align) {
    void *p = g_spare.take_fast ? g_spare.take_fast(n, align) : NULL;
    if (p) __atomic_add_fetch(&g_blocks, 1, __ATOMIC_RELAXED);
    return p;
}
void *spare_take_slow(size_t n) {
    void *p = g_spare.take_slow ? g_spare.take_slow(n) : NULL;
    if (p) __atomic_add_fetch(&g_blocks, 1, __ATOMIC_RELAXED);
    return p;
}
size_t spare_size(void *p) { return __atomic_load_n(&g_blocks, __ATOMIC_RELAXED) ? g_spare.size(p) : 0; }
void spare_give(void *p) {
    g_spare.give(p);
    __atomic_sub_fetch(&g_blocks, 1, __ATOMIC_RELAXED);
}
void spare_tell(char *text, size_t n) { if (n) *text = 0; if (g_spare.tell) g_spare.tell(text, n); }

size_t spare_left(void) { return g_spare.left ? g_spare.left() : 0; }

// Several threads may be out of memory at once. Whoever comes second waits for the first, and then there is some again
enum { WAYS = 6 };
static bool (*g_give_way[WAYS])(void);
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_short;
static unsigned g_times;
void spare_when_empty(bool (*give_way)(void)) {
    for (int i = 0; i < WAYS; i++) if (!g_give_way[i] || g_give_way[i] == give_way) { g_give_way[i] = give_way; return; }
}
bool spare_is_short(void) { return __atomic_load_n(&g_short, __ATOMIC_RELAXED); }
void spare_runs_short(void) { __atomic_store_n(&g_short, true, __ATOMIC_RELAXED); }
bool spare_empty(void) {
    const unsigned times = __atomic_load_n(&g_times, __ATOMIC_ACQUIRE);
    spare_runs_short();
    pthread_mutex_lock(&g_lock);
    bool some = times != g_times;                // (somebody else has just made room)
    for (int i = 0; i < WAYS && !some && g_give_way[i]; i++) if (g_give_way[i]()) { some = true; __atomic_add_fetch(&g_times, 1, __ATOMIC_RELEASE); }
    pthread_mutex_unlock(&g_lock);
    return some;
}
