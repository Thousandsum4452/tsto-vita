// Memory of its own for the sound library, OpenAL Soft.
//
// Music and the sounds of a place are played from the file in pieces: the game hands OpenAL a quarter of a second at a time, and OpenAL takes memory
// for it. That came from the heap, which a very big town fills to the last megabyte. The game borrows from the graphics then (spare.c), OpenAL
// couldn't. Refused once, the game takes the sound for over and starts it again: it reads the whole file, half a megabyte, unpacks it, is
// refused again, ten times a second for each sound, until the app is closed. That is all a memory card can give, and the frames wait for it.
// (0.2.7 to 0.3.6: 1 frame a second from the moment on when the camera came to a place with a sound of its own.)
//
// So OpenAL has a pool here that nobody else takes from. The library is linked with these functions in place of malloc and the like (Makefile: OPENAL).
// When the pool is used up there is still what the heap has, and what the graphics lend.
#include "sound_memory.h"
#include "../android/bionic.h"
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

enum { POOL = 1536 << 10, UNIT = 16 };
// Right before what is given out. A block of the pool is `size` bytes long with this, a multiple of UNIT; one from elsewhere says so
typedef struct { uint32_t size; uint32_t wanted; uint16_t used, elsewhere; uint32_t back; } Head;                          // back: from its start to here
_Static_assert(sizeof(Head) == UNIT, "what is given out lies on a multiple of 16");

static _Alignas(16) uint8_t g_pool[POOL];
static bool g_ready;
static SoundMemory g_count;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

SoundMemory sound_memory(void) { return g_count; }

static Head *at(size_t place) { return (Head *)(void *)(g_pool + place); }
static void *from_pool(size_t n) {               // the first that is large enough. (There are some hundred blocks at most)
    const size_t size = (n + sizeof(Head) + UNIT - 1) & ~(size_t)(UNIT - 1);
    if (n > POOL) return NULL;
    if (!g_ready) { *at(0) = (Head){ .size = POOL }; g_ready = true; }
    for (size_t p = 0; p < POOL; p += at(p)->size) {
        Head *h = at(p);
        if (h->used) continue;
        while (p + h->size < POOL && !at(p + h->size)->used) h->size += at(p + h->size)->size;          // free ones side by side are one
        if (h->size < size) continue;
        if (h->size - size >= 4 * UNIT) { *at(p + size) = (Head){ .size = (uint32_t)(h->size - size) }; h->size = (uint32_t)size; }
        *h = (Head){ .size = h->size, .wanted = (uint32_t)n, .used = 1 };
        g_count.used += h->size;
        if (g_count.used > g_count.most) g_count.most = g_count.used;
        return h + 1;
    }
    return NULL;
}

void *sound_malloc(size_t n);
void *sound_calloc(size_t n, size_t size);
void *sound_realloc(void *p, size_t n);
void *sound_aligned_alloc(size_t align, size_t n);
char *sound_strdup(const char *s);
void sound_free(void *p);

void *sound_malloc(size_t n) {
    pthread_mutex_lock(&g_lock);
    void *p = from_pool(n);
    pthread_mutex_unlock(&g_lock);
    if (p) return p;
    uint8_t *more = n < SIZE_MAX / 2 ? heap_take(n + sizeof(Head) + UNIT) : NULL;
    if (!more) { __atomic_add_fetch(&g_count.refused, 1, __ATOMIC_RELAXED); return NULL; }
    Head *h = (Head *)(((uintptr_t)more + UNIT - 1) & ~(uintptr_t)(UNIT - 1));
    *h = (Head){ .size = (uint32_t)n, .wanted = (uint32_t)n, .used = 1, .elsewhere = 1, .back = (uint32_t)((uint8_t *)h - more) };
    __atomic_add_fetch(&g_count.elsewhere, n, __ATOMIC_RELAXED);
    return h + 1;
}
void sound_free(void *p) {
    if (!p) return;
    Head *h = (Head *)p - 1;
    if (h->elsewhere) {
        __atomic_sub_fetch(&g_count.elsewhere, h->size, __ATOMIC_RELAXED);
        heap_give((uint8_t *)h - h->back);
        return;
    }
    pthread_mutex_lock(&g_lock);
    g_count.used -= h->size;
    h->used = 0;
    pthread_mutex_unlock(&g_lock);
}
void *sound_calloc(size_t n, size_t size) {
    if (size && n > SIZE_MAX / size) return NULL;
    void *p = sound_malloc(n * size);
    if (p) memset(p, 0, n * size);
    return p;
}
void *sound_realloc(void *p, size_t n) {
    if (!p) return sound_malloc(n);
    if (!n) { sound_free(p); return NULL; }
    const size_t had = ((Head *)p - 1)->wanted;
    void *to = sound_malloc(n);
    if (!to) return NULL;
    memcpy(to, p, had < n ? had : n);
    sound_free(p);
    return to;
}
void *sound_aligned_alloc(size_t align, size_t n) { return align <= UNIT ? sound_malloc(n) : NULL; }         // (it asks for 16)
char *sound_strdup(const char *s) {
    const size_t n = strlen(s) + 1;
    char *to = sound_malloc(n);
    return to ? memcpy(to, s, n) : NULL;
}
