#pragma once
// Text screen for setup and errors (before the game's graphics start), and text over the game's picture.
#include <stdbool.h>
#include <stdint.h>

#define SCREEN_BG 0xFF2A1A12u                    // colours: alpha, blue, green, red
#define SCREEN_FG 0xFFF0F0F0u
#define SCREEN_ACCENT 0xFF4FC3F7u

bool screen_open(void);
void screen_close(void);
void screen_clear(const char *title);
void screen_line(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void screen_error(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void screen_progress(float fraction, const char *label);
void screen_wait_button(const char *prompt);     // waits for Cross

// A picture to draw on: 32-bit A8B8G8R8, pitch in pixels
typedef struct { uint32_t *pixels; int pitch, w, h; } Picture;
void screen_note(const Picture *p, const char *text);        // one line in a box near the bottom
void screen_corner(const Picture *p, const char *text);      // a few characters at the top right
