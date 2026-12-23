#pragma once
// Loads the game's Android libraries (32-bit ARM ELF shared objects, armeabi-v7a) at fixed
// addresses and links them to our stand-ins - what Android's dynamic linker does on a phone.
//
//   SoModule *m = so_load("libc++_shared.so", data, size);   // map the segments
//   so_link(m);                                               // relocations, imports
//   so_run_constructors(m);                                   // .init_array
//   void *fn = so_symbol(m, "JNI_OnLoad");
//
// Imports nobody provides become small "missing" stubs: calling one writes its name to the log
// once and returns 0, so a missing stand-in shows up as a log line instead of a crash.
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include "elf32.h"

typedef struct SoModule {
    char name[64];
    uintptr_t base;                 // address of the image's vaddr 0
    size_t code_size, span;         // executable part and whole image (page aligned)
    const Elf32_Dyn *dynamic;
    const Elf32_Sym *syms; uint32_t nsyms;
    const char *strtab;
    const uint32_t *hash;           // DT_HASH (nbucket, nchain, buckets, chains)
    const Elf32_Rel *rel; size_t nrel;
    const Elf32_Rel *jmprel; size_t njmprel;
    void (**init_array)(void); size_t ninit;
    void (**fini_array)(void); size_t nfini;
    void (*init_fn)(void);
    uintptr_t exidx; size_t exidx_count;   // ARM unwind table (PT_ARM_EXIDX), for C++ exceptions
    int missing;                    // imports that became "missing" stubs
    struct SoModule *next;
} SoModule;

SoModule *so_load(const char *name, const void *file, size_t size);
bool so_link(SoModule *m);
void so_run_constructors(SoModule *m);
void *so_symbol(const SoModule *m, const char *name);      // exported by this library
void *so_symbol_any(const char *name);                       // exported by any loaded library
const SoModule *so_module_at(uintptr_t addr);                // which library an address is in
const SoModule *so_modules(void);
// Replaces the function at addr with a jump to fn (for hooks / fixes in the game's code).
void so_hook_arm(uintptr_t addr, void *fn);
// The same for a function that is still wanted: gives a way to call the original, or NULL (then nothing changed). Its first
// two instructions are moved, so they must not depend on where they are (check them first).
void *so_hook_keep(uintptr_t addr, void *fn);
// Name of the export containing addr (nearest symbol below), for crash reports: "fn+0x1c".
const char *so_describe(uintptr_t addr, char *buf, size_t n);
