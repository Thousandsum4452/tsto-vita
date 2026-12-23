// The real vitaGL on the PC bench (GPU=1), as bench/run_game.c uses it.
#pragma once
#include <stddef.h>
extern int bench_width, bench_height;            // the game's screen (run_game.c)
extern int bench_real_width, bench_real_height;  // and its picture
void bench_gl_register(void);
void bench_gl_start(void);
void bench_gl_frame(void);
void bench_gl_pictures(void);                    // pictures by the clock, not by the game's frames (it may stand still)
unsigned bench_gl_video_free(void);              // bytes left in vitaGL's pool
void bench_gl_report(char *s, size_t n);
