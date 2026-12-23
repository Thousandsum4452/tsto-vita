#pragma once
// Where the game's content (EA's CDN files: DLCIndex.zip and the content packages) is found on the
// memory card. The built-in server uses it.
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// The path built into the game (.../simpsons/...)
#define CONTENT_CDN_PREFIX "/netstorage/gameasset/direct/simpsons/"

typedef enum {
    CONTENT_MISSING,             // nowhere on the memory card
    CONTENT_FOUND,               // out: the file
    CONTENT_DAMAGED,             // out: a file of that name that is empty or not a whole zip
} ContentState;

// url: a full address ("http://host/path?query") or just its path. The part after ".../simpsons/"
// (or after "/gameasset/", the address setup writes into the game's settings) is the content's name
// (rel, may be NULL: for log lines). It is looked for:
//   1. at that path in the data folder and in its dlc folder ("dlc/DLCIndex.zip" and
//      "4_13_TheHomer_QX77Q8OYYRAC/1.zip" are found in ux0:data/tsto-vita/dlc/);
//   2. as a package folder copied without the folders above it (its last two parts);
//   3. by its file name anywhere under the dlc folder (a package folder renamed, for instance without
//      its "_QX77Q8OYYRAC" ending, or nested one level deeper). File names carry a revision and a
//      code ("gamescripts-r497432-LYOXW1QI.zip"), so a name match is the same file.
ContentState content_find(const char *url, char *out, size_t n, char *rel, size_t nrel);

// Notes a file the game asked for that is not on the memory card (or only a damaged copy) in
// <data>/missing-content.txt, one path per line, each once: what the user still
// has to copy into the dlc folder.
void content_note_missing(const char *rel);

// For a missing package: whether the memory card has it in another size ("100" when the game asked for
// "25"). size gets the size asked for, have the one on the card.
bool content_other_size(const char *rel, char *size, size_t nsize, char *have, size_t nhave);

// The quick check of a zip: its end record is there. size (may be NULL) gets the file's size.
bool content_zip_ok(const char *path, uint64_t *size);
// The same for the last n bytes of a file that is open already (22 or more; 1 KB is plenty)
bool content_is_zip_end(const unsigned char *last, size_t n);

// Forget the list of files under the dlc folder (it is made again on the next search; the tests use it).
void content_rescan(void);
