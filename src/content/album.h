#pragma once
// The pictures of the town side by side in one file, in the order in which things stand on the map (album.c).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { ALBUM_PAGE = 128 << 10, ALBUM_PAGES = 2560 };                         // it is read a page at a time; 320 MB at most, some 80 for each big town
typedef struct { uint64_t name; uint32_t at, packed, size, crc; uint16_t w, h, unused[2]; } AlbumPicture;       // name: album_name(); at: in the file; packed: deflated

void album_start(uint32_t content);              // opens the one for this set of packages, or begins one
uint64_t album_name(const char *a, const char *b);                          // of a file whose name is these two behind each other
int album_find(uint64_t name);                   // its number, or -1. From any thread, like the next two
AlbumPicture album_picture(int i);
void album_use(int page);                        // it is near: it stays in memory if it is there. As many as there is room for, those used last
bool album_has(int page);                        // in memory
int album_room(void);                            // so many pages can be

bool album_read(int i, void *to);                // unpacked, picture.size bytes; false: damaged, or no memory

void album_rest(bool on);                        // a town is loaded, and needs all the memory: 3 MB are kept meanwhile at most

// Pieces of packages that a window needed when it opened, in the same file: what was needed together lies together (android/readfile.c, KnownFiles)
bool album_piece(int package, uint32_t number, void *to, size_t n);
void album_keep_piece(int package, uint32_t number, const void *data, size_t n);

// The rest is for one thread only (game/pictures.c)
bool album_put_pieces(void);                     // those kept since; false: there were none
bool album_fetch(int page);                      // brings it into memory. false: there is no room for it
bool album_add(uint64_t name, const void *packed, uint32_t packed_size, uint32_t size, int w, int h);          // false: it is full, or this one doesn't fit
void album_write(void);                          // what was added since
typedef struct { int pictures, pages, in_memory, room; unsigned fetched, ms, read; } AlbumCount;                // fetched: pages, in so many ms; read: pictures
AlbumCount album_count(void);                    // the last three since it was asked last
