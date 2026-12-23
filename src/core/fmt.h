#pragma once
// printf/scanf formats for a C library without C99 length modifiers.
// The Vita's newlib is built without them (no %zu, %jd, %td, %hhx) while Android's has them, and both
// the game and our own logs use them. On 32-bit ARM size_t and ptrdiff_t are 32 bits and intmax_t is
// 64, so a format can be rewritten to mean the same thing: z and t dropped, j -> ll, hh -> h (printf).
// scanf's %hh must store one byte, which newlib can't: fmt_vsscanf reads those through an int and
// narrows afterwards. Used on the bench too, so the same path is tested there.
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>

// Returns fmt itself when nothing needs changing (the usual case), else buf holding the rewrite.
const char *fmt_printf(const char *fmt, char *buf, size_t n);
int fmt_vsscanf(const char *s, const char *fmt, va_list ap);
