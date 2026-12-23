#pragma once
// What the log wants to know about the game's pictures (gl_vita.c)
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t count, bytes, most; } PictureCount;
PictureCount gl_pictures(void);

// Memory the game may use beside its heap, with the processor's cache. Call it before vitaGL starts, which would take it
void gl_keep_fast(void);
size_t gl_fast_left(void);
void gl_let_go(void);                             // the app closes: the memory of the pictures is for saving the town. Nothing may be drawn after it
size_t gl_slow_used(void);                       // what the game has in vitaGL's memory, without the cache: slower to read

// The game thinks of a screen of game_w x game_h; its picture is drawn as w x h
void gl_screen(int game_w, int game_h, int w, int h);
