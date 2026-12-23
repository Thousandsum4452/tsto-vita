#pragma once
// Reading zip files (the user's APK, the content packages): list the entries and copy one out, inflating as it
// goes. Only what those need: no zip64, no encryption, stored or deflated entries.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

typedef struct {
    char name[256];
    uint32_t method;          // 0 stored, 8 deflated
    uint32_t comp_size, size, crc;
    uint32_t local_offset;    // offset of the entry's local header
} ZipEntry;

typedef struct {
    FILE *f;
    ZipEntry *entries;
    int count;
} Zip;

bool zip_open(Zip *z, const char *path);
void zip_close(Zip *z);
const ZipEntry *zip_find(const Zip *z, const char *name);
// Copies an entry to a file (made with its folders). progress(done, total) may be NULL.
bool zip_extract(Zip *z, const ZipEntry *e, const char *dest, void (*progress)(uint64_t done, uint64_t total, void *u), void *u);
// Hands an entry's bytes to fn in pieces; fn returns false to stop. False also when the CRC is wrong.
bool zip_stream(Zip *z, const ZipEntry *e, bool (*fn)(const void *data, size_t n, void *ctx), void *ctx);
// Reads a whole (small) entry into memory; free() the result.
void *zip_read(Zip *z, const ZipEntry *e, size_t *size);
bool mkdirs_for(const char *file_path);   // makes the folders a file path needs
