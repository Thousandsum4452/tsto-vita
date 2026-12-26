// Small files that must not get lost.
//
// Up to 0.4.7 the donuts, the settings and the player's number were written over the old file. When the battery went, or the app crashed, in the wrong moment, the file was
// empty: no donuts. Now the new one is written beside the old one (<name>.new), and takes its place when it is whole.
#include "safely.h"
#include <string.h>

static void beside(char *out, size_t n, const char *path) { snprintf(out, n, "%s.new", path); }

FILE *safely_begin(Safely *s, const char *path) {
    char other[520];
    beside(other, sizeof other, path);
    snprintf(s->path, sizeof s->path, "%s", path);
    return s->f = fopen(other, "w");
}
bool safely_end(Safely *s) {
    char other[520];
    beside(other, sizeof other, s->path);
    bool ok = !ferror(s->f);
    if (fclose(s->f) != 0) ok = false;
    if (!ok) { remove(other); return false; }
    remove(s->path);                             // (the Vita doesn't rename over a file that is there)
    return rename(other, s->path) == 0;
}
FILE *safely_read(const char *path) {
    FILE *f = fopen(path, "r");
    if (f) return f;
    char other[520];                             // the app ended between the last two steps: the new one is whole
    beside(other, sizeof other, path);
    return fopen(other, "r");
}
