// See options.h.
#include "options.h"
#include "parts.h"
#include "spots.h"
#include "../jni/java_side.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SOUNDS 0x1a45914u                        // the game's sound manager
#define SET_EFFECTS 0x46e0b4u                    // (it, how loud as a float)
#define SET_MUSIC 0x46e0d8u
#define SET_ASKS 0x11b5d40u                      // "Confirm Donut Spend"
enum { STORE = 91, GEAR = 30380 };               // the store's window, and what its code calls the gear
static uintptr_t g_base;

static const struct { const char *on, *slider; float first; uint32_t set; } g_sounds[] = {
    [SOUND_MUSIC] = { "play_music", "slider_music", 0.5f, SET_MUSIC }, [SOUND_EFFECTS] = { "play_sfx", "slider_sfx", 1.0f, SET_EFFECTS } };

void options_apply(const SoModule *m) { g_base = m && spots_known() ? m->base : 0; }

static bool hide(Part *at, int depth) {
    if (!at || !(at->kind & CONTAINER) || (at->kind & TOUCHED) || !at->parts) return false;
    for (Part **p = at->parts->first; p < at->parts->last; p++) {
        if ((*p)->name == GEAR) { (*p)->visible = (*p)->active = false; return true; }
        if (depth < 6 && hide(*p, depth + 1)) return true;
    }
    return false;
}
void options_frame(void) {
    if (!g_base) return;
    char *all = *(char **)(g_base + WINDOWS), *w = all ? *(char **)(all + 68 + 4 * STORE) : NULL;
    if (w && w[105]) hide(*(Part **)(void *)(w + 8), 0);
}

int options_volume(int which) {
    const char *v = java_pref_get(g_sounds[which].slider);
    const float f = v ? (float)atof(v) : g_sounds[which].first;
    return f <= 0 ? 0 : f >= 1 ? VOLUME_STEPS : (int)(f * VOLUME_STEPS + 0.5f);
}
void options_set_volume(int which, int step) {
    step = step < 0 ? 0 : step > VOLUME_STEPS ? VOLUME_STEPS : step;
    const float f = (float)step / VOLUME_STEPS;
    char text[16];
    snprintf(text, sizeof text, "%.3f", (double)f);
    java_pref_set(g_sounds[which].on, step ? "true" : "false");
    java_pref_set(g_sounds[which].slider, text);
    void *sounds = g_base ? *(void **)(g_base + SOUNDS) : NULL;
    if (!sounds) return;                         // (the game reads the settings when it starts)
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);              // (the game takes a float in a register of the processor)
    ((void (*)(void *, uint32_t))(g_base + g_sounds[which].set))(sounds, bits);
}

bool options_asks(void) {
    const char *v = java_pref_get("prompt_donut_rush");
    return v && *v == 't';
}
void options_set_asks(bool ask) {
    if (g_base && *(void **)(g_base + SOUNDS)) ((void (*)(int))(g_base + SET_ASKS))(ask);
    else java_pref_set("prompt_donut_rush", ask ? "t" : "f");
}
