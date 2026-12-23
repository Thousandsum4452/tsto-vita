#pragma once
// The game's script files, read once in place of up to 120 times (scripts.c).
#include "../loader/so_loader.h"

void scripts_apply(const SoModule *scorpio);     // before the library's constructors run
void scripts_new_frame(void);                    // before each frame: what is kept is only good for one

struct XmlDocument;
int scripts_read_slowly(struct XmlDocument *d, const char *text, size_t n);  // with the game's own reader (bench/check_xml.c)
