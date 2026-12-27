#pragma once
// The game's content packages, unpacked where the game keeps them.
//
// A package on the memory card is a zip, <data>/dlc/GROUP/NAME.zip, with two files in it:
//   0   the list of what the package holds ("BGrm": names and sizes; its CRC32 is in EA's index, signed)
//   1   the content itself, a zip again (its CRC32 is in "0")
// The game wants them unpacked as <data>/app/files/dlc/GROUP/NAME/0 and /1. It can do that itself: it asks the
// built-in server for each package and unpacks it. Up to 0.2.3 it had to, and that went wrong three ways (the
// 0.2.2 and 0.2.3 logs of 22 Dec 2026, and the bench with all 1048 packages):
//   - it reserves 1 MB for every package it has received and not unpacked yet. Phones get them slower than they
//     unpack; from a memory card they came faster, so memory ran out after some 550 MB and the app crashed;
//   - a crash halfway leaves a package with its "0" whole and its "1" cut short, and the game only checks "0";
//   - with all of them in place, a start looks up some 7000 paths, 5 to 10 ms each on a big card: whole
//     minutes in which nothing moves on the screen, which looks like a freeze.
//
// So before the game starts, packages_prepare() makes sure that every package it uses is there and whole:
// checks the ones already unpacked, unpacks the others (and the damaged ones), and says which are not on the
// card. What it finds goes into <data>/app/packages.bin with a copy of all the "0" files, so the next starts
// read that one file. While the game runs, its file calls ask here first
// (g_known_files, src/android/bionic.h).
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int total;                   // packages the game uses (1048); 0: no index on the card
    int ready;                   // unpacked and whole now
    int unpacked;                // unpacked by this call, of which
    int repaired;                //   were there but damaged
    int missing;                 // not on the card, or their zip is damaged (listed in missing-content.txt)
    bool stopped;                // the progress function asked to stop
    unsigned need_mb, free_mb;   // need_mb > 0: not enough free space, nothing was unpacked
} PackagesResult;

// Called often. false: stop (what is done stays done; the next start goes on from there)
typedef bool (*PackagesProgress)(const char *what, float fraction, void *user);

void packages_prepare(PackagesProgress progress, void *user, PackagesResult *r);

// Where the content ("1") of the package with this in its name is, on the card; false: it isn't there
bool packages_find(const char *part, char *path, size_t n);

// Are the files of this language ("it") on the card, those the game asks for when it starts in it?
bool packages_language(const char *lang);

// The copies of the "0" files can go: the game has read them all (it asks for the town).
void packages_release(void);

// How far the game is with reading the packages in (its worker thread, one after the other); false when it
// isn't doing that now.
bool packages_loading(int *done, int *total);

// The town is open: what comes from the packages now is for the game that is played (ready.c, moves.c)
void packages_in_play(void);

// Before the built-in server hands the game a package that it asked for itself (packages_prepare() could not do it):
// waits, 5 seconds at most, until the game has begun to unpack all but 16 of the ones it got (see above: 1 MB each).
void packages_before_delivery(void);
