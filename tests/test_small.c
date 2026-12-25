// The small pictures of all buildings (src/content/small.c): what they look like, and that they are there again after another start, one that was cut off, and not with other packages.
//   test_small first|kept|cut|other      (one after the other, in the same data folder)
#include "../src/content/small.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_passed, g_failed;
#define CHECK(x) do { if (x) g_passed++; else { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

enum { PICTURES = 300, SIDE = 500 };
static uint16_t g_real[SIDE * SIDE], g_out[SIDE * SIDE + 8];
static int w_of(int i) { return 17 + i * 37 % 470; }
static int h_of(int i) { return 9 + i * 53 % 480; }
static uint64_t name_of(int i) { return 0x9e3779b97f4a7c15ull * (uint64_t)(i + 1); }
static void make(int i) {                        // it gets lighter from the left to the right, and red from above to below: that is what a smaller one keeps
    const int w = w_of(i), h = h_of(i);
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) g_real[y * w + x] = (uint16_t)((y * 15 / h) << 12 | (x * 15 / w) << 8 | (i & 15) << 4 | 15);
}
static int worst(int i) {                        // how far a point is from the real one, at most, in steps of its colours
    make(i);
    const int w = w_of(i), h = h_of(i);
    int most = 0;
    for (int k = 0; k < w * h; k++) for (int s = 0; s < 16; s += 4) { const int d = abs((g_real[k] >> s & 15) - (g_out[k] >> s & 15)); if (d > most) most = d; }
    return most;
}
static int right(void) {
    int ok = 0;
    for (int i = 0; i < PICTURES; i++) {
        int w = 0, h = 0;
        if (!small_size(name_of(i), &w, &h) || w != w_of(i) || h != h_of(i)) continue;
        g_out[w * h] = 0xbeef;                   // (nothing is written behind it)
        ok += small_draw(name_of(i), g_out, w, h) && worst(i) <= 5 && g_out[w * h] == 0xbeef;
    }
    return ok;
}
static int put_all(void) { int in = 0; for (int i = 0; i < PICTURES; i++) { make(i); in += small_add(name_of(i), g_real, w_of(i), h_of(i)); } return in; }

int main(int argc, char **argv) {
    const char *how = argc > 1 ? argv[1] : "first";
    char s[400];
    snprintf(s, sizeof s, "mkdir -p %s/app", plat_data_dir());
    CHECK(system(s) == 0);
    snprintf(s, sizeof s, "%s/app/small.bin", plat_data_dir());
    if (!strcmp(how, "cut")) {                   // the battery was empty while one was written
        FILE *f = fopen(s, "r+b");
        fseek(f, 0, SEEK_END);
        const long size = ftell(f);
        fclose(f);
        CHECK(truncate(s, size - 100) == 0);
    }
    CHECK(!small_add(name_of(1), g_real, 20, 20));                           // not before it was read
    small_start(!strcmp(how, "other") ? 8 : 7);
    while (small_load()) { }
    CHECK(small_count().loaded);
    if (!strcmp(how, "first") || !strcmp(how, "other")) {
        CHECK(small_count().pictures == 0 && !small_has(name_of(1)));
        CHECK(put_all() == PICTURES);
        CHECK(!small_add(name_of(1), g_real, w_of(1), h_of(1)));             // it is there already
        CHECK(!small_draw(name_of(1), g_out, w_of(1) + 1, h_of(1)));         // of another size
        CHECK(!small_draw(1, g_out, 10, 10));
        CHECK(!small_add(1, g_real, 2000, 10) && !small_add(1, g_real, 0, 10));
        CHECK(right() == PICTURES);
    } else {
        const bool cut = !strcmp(how, "cut");
        CHECK(small_count().pictures == (cut ? PICTURES - 1 : PICTURES));
        if (cut) CHECK(put_all() == 1);          // only the lost one goes in again
        CHECK(right() == PICTURES);
    }
    printf("small pictures (%s start): %d passed, %d failed\n", how, g_passed, g_failed);
    return g_failed != 0;
}
