// The game's shaders, made for the Vita before the game starts (shaders.c).
#pragma once
#include "../loader/symbols.h"

// Makes the usual ones; call it after the graphics start, on the thread that draws. Returns how many failed: the game
// can run without them (its own text is used instead, see shaders.c).
int shaders_prepare(void);

// The game has drawn with them for a while: what was made is kept for the next start
void shaders_work(void);

// The game's shader calls, to put over gl_syms.c with sym_override_table()
extern const SymEntry g_shader_syms[];
