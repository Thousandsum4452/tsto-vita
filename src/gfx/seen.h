#pragma once
// From where the town is looked at: matrices of 4 by 4, row after row. The map is always looked at from the same side, so going from one such place to another
// is moving the picture and making it larger or smaller.
#include <math.h>
#include <stdbool.h>
#include <string.h>

static const float SEEN_AS_IT_IS[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
static inline void seen_both(float *out, const float *a, const float *b) {
    for (int i = 0; i < 4; i++) for (int k = 0; k < 4; k++) out[i * 4 + k] = a[i * 4] * b[k] + a[i * 4 + 1] * b[4 + k] + a[i * 4 + 2] * b[8 + k] + a[i * 4 + 3] * b[12 + k];
}
static inline bool seen_is_flat(const float *m) { return m[12] == 0 && m[13] == 0 && m[14] == 0 && m[15] == 1; }      // nothing gets smaller with the distance
// What brings a place in the old picture to where it is in the new one: now * (old backwards)
static inline bool seen_from_old_to_new(float *out, const float *now, const float *old) {
    if (!seen_is_flat(now) || !seen_is_flat(old)) return false;
    const float a = old[0], b = old[1], c = old[2], d = old[4], e = old[5], f = old[6], g = old[8], h = old[9], i = old[10];
    const float all = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g);
    if (!(fabsf(all) > 1e-30f)) return false;
    float back[16] = { (e * i - f * h) / all, (c * h - b * i) / all, (b * f - c * e) / all, 0, (f * g - d * i) / all, (a * i - c * g) / all, (c * d - a * f) / all, 0,
                       (d * h - e * g) / all, (b * g - a * h) / all, (a * e - b * d) / all, 0, 0, 0, 0, 1 };
    for (int r = 0; r < 3; r++) back[r * 4 + 3] = -(back[r * 4] * old[3] + back[r * 4 + 1] * old[7] + back[r * 4 + 2] * old[11]);
    seen_both(out, now, back);
    return true;
}
// Only moved, nearer or further away: the same everywhere
static inline bool seen_only_moved(const float *to) {
    return fabsf(to[1]) + fabsf(to[4]) + fabsf(to[2]) + fabsf(to[6]) <= 1e-3f && to[0] > 0.5f && to[5] > 0.5f && to[0] < 2 && to[5] < 2;
}
