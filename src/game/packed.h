#pragma once
// The game's packed files (packed.c): entries of its .zip packages, as it has them open.
#include "../loader/so_loader.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uintptr_t *functions; } GameFile;
enum { DO_DELETE = 1, DO_READ = 2, DO_CLOSE = 18, DO_SEEK = 19 };            // places in their table of functions
typedef struct { uint32_t text, end, offset; uint16_t method, unused; uint32_t crc, packed_size, size; } ZipEntry;               // text, end: the two parts of its name, as numbers
typedef struct { uint32_t a[8]; GameFile *file; } Package;
typedef struct {
    uintptr_t *functions;
    uint32_t a[2], at;                           // at: in the unpacked file
    uint32_t b[3];
    uint8_t open, c[3];
    uint32_t zlib[14];
    uint32_t d[2];
    Package *package;
    ZipEntry *entry;
    void *input;                                 // what zlib still has to unpack
    uint32_t packed_at;                          // how much of the packed file has been read
} PackedFile;
enum { STORED = 0, DEFLATED = 8 };

bool packed_is(const PackedFile *f);             // one of these, and open
bool packed_read_all(PackedFile *f, void *to);   // the whole file, entry->size bytes; from any thread
// The same in two steps: as it is in the package (heap_take()n; NULL: it isn't deflated, or can't be read), and unpacked from there
uint8_t *packed_read_as_is(PackedFile *f);
bool packed_unpack(const PackedFile *f, const uint8_t *packed, void *to);
void packed_done(PackedFile *f);                 // closes it, as the game does
const char *packed_text(uint32_t number);        // of a name
void packed_apply(const SoModule *scorpio);
