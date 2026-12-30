#pragma once
#include <stdbool.h>
// Looks at the game's missions (quests.c).
void quest_show(const char *name);
void quests_list(const char *path);
void quests_play(const char *names, const char *out);
bool quests_plays(void);
void quests_calm(void);
void quests_signs(void);
