#pragma once
// What the log wants to know about the game's pictures (gl_vita.c)
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { uint32_t count, bytes, most; } PictureCount;
PictureCount gl_pictures(void);

// Memory the game may use beside its heap, with the processor's cache. Call it before vitaGL starts, which would take it
void gl_keep_fast(void);
size_t gl_fast_left(void);
void gl_let_go(void);                             // the app closes: the memory of the pictures is for saving the town. Nothing may be drawn after it
size_t gl_slow_used(void);                       // what the game has in vitaGL's memory, without the cache: slower to read

// What is drawn right now, as a PNG of half the size the game thinks its screen has: a picture of the town is put together from those
bool gl_save_screen(const char *path);

// The game's sheet of icons and buttons is made for smaller screens than it is drawn on here, above all the money that drops.
// This one of the game's pictures (the key: gl_picture_key of its dots) has its edges drawn harder when the game loads it:
// the same size and memory, so it costs nothing while playing
uint32_t gl_picture_key(const void *dots, size_t bytes);
void gl_sharpen(uint32_t key);

// Another picture in place of one of the game's (the same key, w and h), made when the game hands it over, and no memory is held for it in between.
// make: false: the game's stays. No make: the picture is empty
typedef bool (*GlMake)(const void *was, void *to, int w, int h, bool four_bits);
void gl_replace(uint32_t key, int w, int h, GlMake make);

// The pages with the town's big pictures in half the memory (squeeze.c). To be said before the first of them is made; true: they are
void gl_squeeze(bool on);
bool gl_squeezes(void);
bool gl_is_squeezed(unsigned texture);
enum { GL_SQUEEZED_SIDE = 2048 };                // the others have places that don't begin at a multiple of 4 dots, and are small anyway

// The game thinks of a screen of game_w x game_h; its picture is drawn as w x h
void gl_screen(int game_w, int game_h, int w, int h);
