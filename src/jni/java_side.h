#pragma once
// What the rest of the app tells the fake Java side, and the parts of it split into other files.
#include "jni.h"

typedef struct {
    int width, height;                           // the game's screen in pixels
    char language[8], country[8];                // "en", "US"
} JavaConfig;

void java_configure(const JavaConfig *c);

// When the phone's start-up threads (asset copying) would have finished: after the activity resumed
void java_set_threads_complete(bool done);
// "completed" for the video the game waits for, or -1 when it waits for none; asked once per frame
int java_take_video_answer(void);
// the game asked whether it may write a picture: true once
bool java_take_write_question(void);
int java_take_share_answer(void);      // how saving the picture of the town went (1 done, 3 failed), once; else 0

// Android's SharedPreferences, kept in <data>/prefs.txt
const char *java_pref_get(const char *key);
void java_pref_set(const char *key, const char *value);
extern void (*java_game_log)(const char *line);  // gets every line of the game's own log
// The volumes of a first start (0 to 1), from the manifest's settings; nothing when there are some already
void java_first_volumes(const char *init_meta);

// java_nimble.c: EA's Nimble SDK (com/ea/nimble/...) and the rest
JavaFn java_find_method_more(const char *cls, const char *name, const char *sig);
bool java_field_default_more(const char *cls, const char *name, const char *sig, jvalue *out);
// Runs one Nimble lifecycle step ("setup", "restore", "suspend", "resume") on every C++ component the game
// registered, in the order it registered them (what Java's component manager does on a phone).
void java_nimble_lifecycle(const char *step);
bool java_wants_to_leave(void);                   // the player said yes to leaving the game
