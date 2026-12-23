#pragma once
// EA's signatures on the content packages, checked faster (signatures.c).
#include "../loader/so_loader.h"

void signatures_apply(const SoModule *scorpio);
void signatures_new_frame(void);                 // before each frame: gives the memory back when it isn't used any more
