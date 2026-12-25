#pragma once
// Watches the main loop, on a thread of its own.
//
// The game does much of its loading inside single frames: 20 seconds for one step before the title in the 0.2.3
// log, longer for a town. Nothing moves on the screen then and the main loop reads no buttons, which looks exactly
// like a freeze. So while frames take long, this thread
//   - writes "One moment..." with the seconds over the picture (a counter that runs: not frozen);
//   - closes the app when START + SELECT are held;
//   - writes what the game is doing to the log, and the log to the memory card;
//   - keeps the Vita from dimming its screen and going to sleep.
// It also shows the frame counter, and every 30 seconds writes a line on how the game runs to the log.
#include <stdbool.h>
#include <stdint.h>

bool watch_combo_held(void);                     // START + SELECT are down now
void watch_start(int width, int height);         // once vitaGL runs, with the size of its pictures
void watch_frame(void);                          // the main loop, before every frame of the game
void watch_drawn(void);                          // and when the game is done with it, before it goes to the screen
void watch_pause(bool on);                       // the START menu is open: no frames come
void watch_closely(void);                        // the console was in standby: for a minute the log says every 5 seconds how the game runs
uint32_t watch_slowest(void);                    // the longest frame since the last call, in ms; one that isn't over counts too
bool watch_is_closing(void);
void watch_closing(const char *text);            // the main loop has ended: only this text, no buttons
