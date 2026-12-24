// The sound library's own memory (src/audio/sound_memory.c)
#include "../src/android/bionic.h"
#include "../src/audio/sound_memory.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

void *sound_malloc(size_t n);
void *sound_calloc(size_t n, size_t size);
void *sound_realloc(void *p, size_t n);
void *sound_aligned_alloc(size_t align, size_t n);
char *sound_strdup(const char *s);
void sound_free(void *p);

enum { MANY = 300 };
static uint8_t *g_p[MANY];
static size_t g_n[MANY];
static bool is_all(const uint8_t *p, size_t n, int c) { for (size_t i = 0; i < n; i++) if (p[i] != (uint8_t)c) return false; return true; }

int main(void) {
    bool lie_well = true, kept = true, zero = true;
    srand(3);
    for (int round = 0; round < 200000; round++) {
        const int i = rand() % MANY;
        if (g_p[i]) {
            if (!is_all(g_p[i], g_n[i], i)) kept = false;
            if (rand() % 3 == 0) {
                const size_t n = 1 + (size_t)rand() % 30000;
                uint8_t *p = sound_realloc(g_p[i], n);
                if (!p || !is_all(p, n < g_n[i] ? n : g_n[i], i)) { kept = false; break; }
                memset(g_p[i] = p, i, g_n[i] = n);
            } else { sound_free(g_p[i]); g_p[i] = NULL; }
            continue;
        }
        g_n[i] = 1 + (size_t)rand() % (rand() % 8 ? 2000 : 40000);
        g_p[i] = rand() % 2 ? sound_calloc(1, g_n[i]) : sound_aligned_alloc(16, g_n[i]);
        if (!g_p[i]) { kept = false; break; }
        if ((uintptr_t)g_p[i] % 16) lie_well = false;
        memset(g_p[i], i, g_n[i]);
    }
    CHECK(kept);    // 200,000 times taken, made larger or smaller and given back: nobody writes into another's
    CHECK(lie_well);    // all on multiples of 16
    for (int i = 0; i < MANY; i++) { sound_free(g_p[i]); g_p[i] = NULL; }
    CHECK(!sound_memory().used && !sound_memory().elsewhere);    // all of it is back

    int n = 0;
    while (n < MANY && !sound_memory().elsewhere) { g_n[n] = 50000; g_p[n] = sound_malloc(50000); if (!g_p[n]) break; memset(g_p[n], n, 50000); n++; }
    CHECK(n > 25 && sound_memory().elsewhere == 50000);    // the pool is full, and the last is from elsewhere
    for (int i = 0; i < n; i++) { if (!is_all(g_p[i], 50000, i)) kept = false; sound_free(g_p[i]); }
    CHECK(kept && !sound_memory().used && !sound_memory().elsewhere);    // and all is back again
    uint8_t *all = sound_calloc(1, 1400000);
    for (int i = 0; all && i < 1400000; i++) if (all[i]) zero = false;
    CHECK(all && zero && !sound_memory().elsewhere);    // the pool is in one piece again, and calloc's is zero
    sound_free(all);
    CHECK(!sound_malloc(SIZE_MAX - 4) && !sound_calloc(SIZE_MAX / 2, 4));    // too much is refused
    char *s = sound_strdup("alsoft");
    CHECK(s && !strcmp(s, "alsoft"));    // a text
    sound_free(s);
    sound_free(NULL);
    printf("sound memory: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
