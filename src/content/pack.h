#pragma once
// What is kept on the memory card between two starts is packed (deflate): the card gives 9 MB a second, unpacking makes ten times that.
#include <stdbool.h>
#include <stddef.h>

size_t pack(void *to, size_t room, const void *from, size_t n);              // its size now; 0: it isn't worth it
bool pack_open(void *to, size_t n, const void *from, size_t packed);         // false: damaged (n is what must come out)
