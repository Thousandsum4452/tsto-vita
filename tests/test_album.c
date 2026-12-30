// The album (src/content/album.c): what goes in comes out, also after another start, one that was cut off, and with a file that is damaged.
//   test_album first|kept|cut|damaged|other      (one after the other, in the same data folder)
#include "../src/content/album.h"
#include "../src/android/spare.h"
#include "../src/content/pack.h"
#include "../src/android/spare.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_passed, g_failed;
#define CHECK(x) do { if (x) g_passed++; else { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

enum { PICTURES = 600, MOST = 60000 };
static uint8_t g_plain[MOST], g_packed[MOST + 1000], g_out[MOST];
static uint32_t size_of(int i) { return 3000 + (uint32_t)i * 7919u % 50000; }
static void make(int i) {                        // half of it can be packed, half can't
    uint32_t x = (uint32_t)i * 2654435761u + 1;
    for (uint32_t k = 0; k < size_of(i); k++) { x = x * 1664525 + 1013904223; g_plain[k] = k % 200 < 100 ? (uint8_t)(x >> 24) : (uint8_t)i; }
}
// Memory has run short beside the heap, but the heap itself has a lot free: then there may be more than the fewest pages. And they go when the heap needs it
static void test_heap_room(void) {
    enum { BLOCKS = 600, SIZE = 100 << 10 };
    static void *block[BLOCKS], *last;
    spare_runs_short();
    album_rest(true);
    album_rest(false);
    for (int page = 0; page < 60; page++) album_fetch(page);
    CHECK(album_count().room == 24);
    for (int i = 0; i < BLOCKS; i++) memset(block[i] = malloc(SIZE), 1, SIZE);
    last = malloc(1000);
    for (int i = 0; i < BLOCKS; i++) free(block[i]);
    plat_sleep_ms(2100);                         // (it is asked every two seconds)
    int n = 0;
    for (int page = 0; page < 60; page++) n += album_fetch(page);
    printf("%d pages there are, room for %d\n", n, album_count().room);
    CHECK(album_count().room > 24 || n <= 24);
    for (int i = 0; i < BLOCKS; i++) memset(block[i] = malloc(SIZE), 1, SIZE);
    plat_sleep_ms(2100);
    album_room();
    CHECK(album_count().room == 24);
    for (int i = 0; i < BLOCKS; i++) free(block[i]);
    free(last);
}
static uint64_t name_of(int i) { char a[20]; snprintf(a, sizeof a, "picture%d", i); return album_name(a, ".rgb"); }
static bool put(int i) {
    make(i);
    const size_t n = pack(g_packed, sizeof g_packed, g_plain, size_of(i));
    return n && album_add(name_of(i), g_packed, (uint32_t)n, size_of(i), i, i + 1);
}
static int right(int from, int to) {
    int ok = 0;
    for (int i = from; i < to; i++) {
        const int at = album_find(name_of(i));
        if (at < 0 || album_picture(at).size != size_of(i)) continue;
        make(i);
        memset(g_out, 0, sizeof g_out);
        ok += album_read(at, g_out) && !memcmp(g_out, g_plain, size_of(i)) && album_picture(at).w == i;
    }
    return ok;
}
static void path(char *out, size_t n, const char *name) { snprintf(out, n, "%s/app/%s", plat_data_dir(), name); }

int main(int argc, char **argv) {
    const char *how = argc > 1 ? argv[1] : "first";
    char dir[300], file[300], index[300];
    snprintf(dir, sizeof dir, "mkdir -p %s/app", plat_data_dir());
    CHECK(system(dir) == 0);
    path(file, sizeof file, "album.bin");
    path(index, sizeof index, "album.idx");
    if (!strcmp(how, "cut")) {                   // half a page and half an entry more, as when the battery is empty
        FILE *f = fopen(file, "ab"); fwrite(g_out, 1, 50000, f); fclose(f);
        f = fopen(index, "ab"); fwrite(g_out, 1, 13, f); fclose(f);
    }
    if (!strcmp(how, "damaged")) { FILE *f = fopen(file, "r+b"); for (int i = 0; i < 40; i++) { fseek(f, i * 100000L, SEEK_SET); fputc(0x55, f); fputc(0xaa, f); } fclose(f); }

    album_start(!strcmp(how, "other") ? 43 : 42);
    if (!strcmp(how, "first") || !strcmp(how, "other")) {
        CHECK(album_find(name_of(1)) < 0);
        int in = 0;
        for (int i = 0; i < PICTURES; i++) in += put(i);
        CHECK(in == PICTURES);
        CHECK(!put(5));                          // it is there already
        CHECK(right(0, PICTURES) == PICTURES);
        album_write();
        const AlbumCount c = album_count();
        CHECK(c.pictures == PICTURES && c.in_memory <= c.room && c.room >= 24);
    } else if (!strcmp(how, "kept") || !strcmp(how, "cut")) {
        const int had = album_count().pictures, more = !strcmp(how, "cut") ? 100 : 0;
        CHECK(had > PICTURES - 30 && had <= PICTURES + 100);                 // (the last page may not have been worth it)
        CHECK(right(0, PICTURES) >= PICTURES - 30);
        if (more) { int in = 0; for (int i = PICTURES; i < PICTURES + more; i++) in += put(i); CHECK(in == more && right(PICTURES, PICTURES + more) == more); CHECK(right(0, PICTURES) >= PICTURES - 30); }
        CHECK(!album_fetch(ALBUM_PAGES - 1) && !album_fetch(-1));
        CHECK(album_fetch(0) && album_has(0));
        CHECK(!more || album_count().room > 24);
        if (more) test_heap_room();
        album_rest(true);                        // (with a page that is being filled its 24 stay, or that would be lost)
        CHECK(album_count().room == (more ? 24 : 0));
        CHECK(more || (!album_has(0) && !album_read(album_find(name_of(3)), g_out)));
        if (more) CHECK(right(PICTURES, PICTURES + more) == more);
        album_rest(false);
        CHECK(right(0, 10) == 10);
        uint8_t piece[16384];
        for (size_t i = 0; i < sizeof piece; i++) piece[i] = (uint8_t)(rand() >> 8);
        if (!album_piece(7, 3, g_out, sizeof piece)) { album_keep_piece(7, 3, piece, sizeof piece); CHECK(album_put_pieces() && album_piece(7, 3, g_out, sizeof piece) && !memcmp(g_out, piece, sizeof piece)); }
        CHECK(!album_put_pieces() && !album_piece(7, 4, g_out, sizeof piece) && !album_piece(7, 3, g_out, 100));
    } else {
        const int ok = right(0, PICTURES);       // what is damaged says so, the rest is right
        CHECK(ok < PICTURES - 20 && ok > PICTURES - 100);
    }
    printf("album (%s start): %d passed, %d failed\n", how, g_passed, g_failed);
    return g_failed != 0;
}
