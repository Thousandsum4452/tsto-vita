// What a loading reads, read ahead in the next one (src/content/in_order.c): it is right, also when the game asks for other things, in another order or for some of it twice.
#include "../src/content/in_order.h"
#include "../src/content/ready.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int g_passed, g_failed;
#define CHECK(x) do { if (x) g_passed++; else { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static bool g_full = true;
bool ready_is_full(void) { return g_full; }

enum { PIECES = 3000 };                          // some 24 MB: more than is in memory at a time
static uint8_t g_data[64 << 10], g_out[64 << 10];
static int package_of(int i) { return i * 7 % 311; }
static uint32_t at_of(int i) { return (uint32_t)i * 70000u; }
static size_t size_of(int i) { return 100 + (size_t)i * 977 % 16000; }
static void make(int i) { for (size_t k = 0; k < size_of(i); k++) g_data[k] = (uint8_t)(i * 31 + (int)k * 7 + (int)(k >> 8)); }
static bool get(int i) {
    make(i);
    memset(g_out, 0, sizeof g_out);
    const size_t n = in_order_get(package_of(i), at_of(i), g_out, size_of(i));
    if (n && (n != size_of(i) || memcmp(g_out, g_data, n))) { CHECK(!"another piece than the one that was asked for"); return false; }
    return n != 0;
}
static bool is_there(void) { char path[300]; snprintf(path, sizeof path, "%s/app/in-order.bin", plat_data_dir()); const int h = plat_open(path, false); if (h >= 0) plat_close(h); return h >= 0; }
static void record(uint32_t content) {
    in_order_start(content);
    for (int i = 0; i < PIECES; i++) {
        if (get(i)) CHECK(!"there is nothing yet");
        make(i);
        in_order_add(package_of(i), at_of(i), g_data, size_of(i), i == 50 ? size_of(i) + 1000 : size_of(i));          // 50: its package ended there
        if (i % 100 == 0) { make(3); in_order_add(package_of(3), at_of(3), g_data, size_of(3), size_of(3)); }       // one that is wanted again and again
    }
    in_order_end();
}

int main(void) {
    char s[400];
    snprintf(s, sizeof s, "mkdir -p %s/app", plat_data_dir());
    CHECK(system(s) == 0);
    record(1);
    CHECK(is_there());

    in_order_start(1);                              // all in the same order
    int found = 0;
    for (int i = 0; i < PIECES; i++) { found += get(i); if (i % 100 == 0) get(3); if (i % 500 == 0) plat_sleep_ms(5); }
    printf("in the same order: %d of %d\n", found, PIECES);
    CHECK(found >= PIECES - 2);
    in_order_end();
    CHECK(is_there());                           // (it was good: it stays)

    in_order_start(1);                              // the one that was cut off by the end of its package, and a part of one
    for (int i = 0; i < 50; i++) get(i);
    make(50);
    CHECK(in_order_get(package_of(50), at_of(50), g_out, size_of(50) + 1000) == size_of(50) && !memcmp(g_out, g_data, size_of(50)));
    make(52);
    CHECK(in_order_get(package_of(52), at_of(52) + 10, g_out, 40) == 40 && !memcmp(g_out, g_data + 10, 40));
    in_order_end();

    in_order_start(1);                              // a part is left out, others are asked for that aren't there
    found = 0;
    for (int i = 0; i < 600; i++) { found += get(i); if (i % 3 == 0) CHECK(!in_order_get(4000, (uint32_t)i, g_out, 100)); }
    for (int i = 1900; i < PIECES; i++) { found += get(i); if (i % 5 == 0) CHECK(!in_order_get(4000, (uint32_t)i, g_out, 100)); }
    printf("with a gap: %d of %d\n", found, 600 + PIECES - 1900);
    CHECK(found > 1600);
    in_order_end();
    CHECK(is_there());

    in_order_start(1);                              // one from far down is asked for first, as on the Vita: that must not cost all before it
    found = get(2000);
    for (int i = 0; i < PIECES; i++) if (i != 2000) found += get(i);
    printf("a late one first: %d of %d\n", found, PIECES);
    CHECK(found >= PIECES - 2);
    in_order_end();
    CHECK(is_there());

    in_order_start(1);                              // backwards: none is where it was, all are in the file
    found = 0;
    for (int i = PIECES; i-- > 0; ) found += get(i);
    printf("backwards: %d of %d\n", found, PIECES);
    CHECK(found >= PIECES - 2);
    in_order_end();
    CHECK(is_there());

    in_order_start(1);                              // nearly everything is another one: the file goes, and is made anew
    get(0);
    for (int i = 0; i < 500; i++) CHECK(!in_order_get(4001, (uint32_t)i, g_out, 100));
    in_order_end();
    CHECK(!is_there());
    record(1);
    CHECK(is_there());
    char path[300];                              // one byte is another one: that piece doesn't come from here, and the file is made anew
    snprintf(path, sizeof path, "%s/app/in-order.bin", plat_data_dir());
    FILE *f = fopen(path, "r+b");
    fseek(f, 1000000, SEEK_SET);
    const int was = fgetc(f);
    fseek(f, 1000000, SEEK_SET);
    fputc(was ^ 1, f);
    fclose(f);
    in_order_start(1);
    found = 0;
    for (int i = 0; i < 400; i++) found += get(i);
    CHECK(found >= 390 && found < 400);
    in_order_end();
    CHECK(!is_there());
    record(1);
    in_order_start(2);                              // other packages
    CHECK(!get(0));
    in_order_drop();
    CHECK(!is_there());
    g_full = false;                              // everything had room in memory
    record(3);
    CHECK(!is_there());
    printf("read ahead: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed != 0;
}
