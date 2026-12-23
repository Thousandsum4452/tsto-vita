#include "symbols.h"
#include "../core/log.h"
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

// A plain hash table (open addressing); filled once at start-up, read-only afterwards.
#define CAP 4096
typedef struct { const char *name; void *addr; } Slot;
static Slot g_slots[CAP];
static size_t g_count;

static uint32_t hash_name(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) { h ^= (unsigned char)*s++; h *= 16777619u; }
    return h;
}

static void add_table(const SymEntry *t, bool warn) {
    for (; t && t->name; t++) {
        uint32_t i = hash_name(t->name) & (CAP - 1);
        while (g_slots[i].name && strcmp(g_slots[i].name, t->name)) i = (i + 1) & (CAP - 1);
        if (g_slots[i].name) {
            if (warn) LOGW("sym", "%s given twice; the later one is used", t->name);
            g_slots[i].addr = t->addr;
            continue;
        }
        if (g_count + 1 >= CAP * 3 / 4) { LOGE("sym", "symbol table full (raise CAP)"); abort(); }
        g_slots[i].name = t->name; g_slots[i].addr = t->addr; g_count++;
    }
}

void sym_register_table(const SymEntry *t) { add_table(t, true); }
void sym_override_table(const SymEntry *t) { add_table(t, false); }

void *sym_lookup(const char *name) {
    uint32_t i = hash_name(name) & (CAP - 1);
    while (g_slots[i].name) {
        if (!strcmp(g_slots[i].name, name)) return g_slots[i].addr;
        i = (i + 1) & (CAP - 1);
    }
    return NULL;
}

