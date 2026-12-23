#pragma once
// First-start setup: takes what the game needs out of the user's own APK, which they copy to
// <data folder>/game.apk (any *.apk there is found): the three 32-bit ARM libraries, the assets the
// game reads (core/, audio/) and the settings text for ScorpioJNI.init. Done again only when the APK
// changes. Nothing of the game is in this app; it all comes from the user's file.
#include <stdbool.h>
#include <stddef.h>

typedef enum { SETUP_OK, SETUP_NO_APK, SETUP_BAD_APK, SETUP_FAILED } SetupResult;
typedef void (*SetupProgress)(const char *what, float fraction, void *user);

SetupResult setup_run(SetupProgress progress, void *user, char *msg, size_t msgn);

// Where setup put things (host paths)
const char *setup_lib_dir(void);                 // <data>/lib
char *setup_load_init_meta(void);                // the settings text (malloc'd), or NULL

// The game's servers, answered inside the app (see src/server)
#define SETUP_MAYHEM_URL "http://mayhem.tsto.local"
#define SETUP_DLC_URL "http://dlc.tsto.local/gameasset/"
