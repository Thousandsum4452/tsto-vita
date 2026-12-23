#pragma once
// One set of corners for all buildings that look the same (shapes.c).
#include "../loader/so_loader.h"

void shapes_apply(const SoModule *scorpio);
uint32_t shapes_shared_bytes(void);              // what the shared ones take
