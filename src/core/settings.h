#pragma once
// The app's own settings: <data>/settings.txt, "name=value" lines, written at every change.
const char *settings_get(const char *name, const char *otherwise);
int settings_number(const char *name, int otherwise);
void settings_set(const char *name, const char *value);
void settings_set_number(const char *name, int value);
