#pragma once
// Running the game: loading its libraries and driving it the way Android's Java side would
// (start order, frames, touch, pause/resume, leaving). Shared by the Vita app and the bench.
#include <stdbool.h>

typedef struct {
    const char *lib_dir;         // host folder with libc++_shared.so, libNimble.so, libscorpio-neon.so
    int width, height;           // screen size in pixels
    const char *init_meta;       // the manifest's meta-data as "key=value" lines (ScorpioJNI.init)
    bool game_log;               // switch the game's own log on (patches.c)
} GameSetup;

bool game_load(const GameSetup *s);   // load, link, constructors and JNI_OnLoad, in Android's order
bool game_start(void);                // the Java calls Android makes before the first frame
// What the settings say and what the game does: whatever differs is set right, and the log says how it is. When a town opens, and after each menu
void game_settings(const char *when);
int game_width(void);
int game_height(void);
void game_frame(void);                // one frame (BGCoreJNIBridge.OGLESRender)
void game_touch(int action, int id, int x, int y);   // action: 0 down, 1 move, 2 up
void game_forget_fingers(void);        // whatever it believes to be on the screen
void game_back(void);                 // Android's back button: closes a window
// How far the game is, as its own log says it
typedef enum { GAME_STARTS, GAME_TITLE, GAME_LOADS, GAME_IN_TOWN } GameStage;
GameStage game_stage(void);
bool game_goes_on(void);              // call it before each frame while a town is being chosen or loaded: gets the game past its title,
                                      // and says no while there should be no frame, since the game waits for its town (towns.h)
void game_memory_is_low(void);        // as Android says it: the game gives back what it doesn't need at the moment
void game_watch_memory(void);         // before each frame: says so when it is time (only the biggest towns get there)
void game_pause(void);                // the phone's pause: the game saves and gives its town back
bool game_save_and_pause(void);       // the same before the app closes, and waits until the town is saved. false: no save came
