#pragma once
// Pictures in half the memory (squeeze.c).
#include <stdbool.h>
#include <stdint.h>

// RGBA4444 (red in the highest bits, the colours as dark as they are solid) to the 16 bytes of a DXT5 block for each 4 x 4 dots, with the colours in full:
// the shader has to multiply them with how solid they are
static inline uint32_t squeezed_size(int w, int h) { return (uint32_t)((w + 3) / 4) * (uint32_t)((h + 3) / 4) * 16; }
// A whole picture, its blocks row after row. quick: a quarter of the work, and nearly as good. (Beyond its edge, up to the next multiple of 4, there is nothing)
void squeeze(const uint16_t *from, int w, int h, bool quick, uint8_t *to);
// Into a square page, whose blocks lie in the order the Vita wants. x and y in dots, multiples of 4: the one is squeezed already, the other on the way, with a quarter of the work: for what is only
// shown for a moment
void squeezed_into(uint8_t *page, int x, int y, const uint8_t *blocks, int w, int h);
void squeeze_into(uint8_t *page, int x, int y, const uint16_t *from, int w, int h);
