#pragma once
// The stand-ins we give the game's libraries for what Android would have given them (libc, libm,
// pthread, GLES, OpenAL, liblog, ...). Each stand-in file declares a table:
//
//   const SymEntry g_libc_string_syms[] = { SYM(strlen), SYM_AS("fopen", bx_fopen), SYM_END };
//
// and registers it at start-up with sym_register_table(). The loader asks sym_lookup() first, then
// the other loaded libraries (e.g. libc++_shared.so for C++ ABI symbols).
#include <stddef.h>
#include <stdint.h>

typedef struct { const char *name; void *addr; } SymEntry;

#define SYM(fn)          { #fn, (void *)(fn) }
#define SYM_AS(name, fn) { name, (void *)(fn) }
#define SYM_END          { NULL, NULL }

void sym_register_table(const SymEntry *table);
void sym_override_table(const SymEntry *table);   // replaces earlier entries of the same name, on purpose
void *sym_lookup(const char *name);     // NULL if no stand-in
