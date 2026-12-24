#pragma once
// The signs over buildings that aren't on the screen (farsigns.c).
#include "parts.h"
#include "../loader/so_loader.h"

void farsigns_begin(void);                       // the game goes through all signs now, and puts each where its building is
void farsigns_end(void);
void farsigns_follow(const Part *sign);          // this one always knows where it is: somebody is on the way there
void farsigns_apply(const SoModule *scorpio);
