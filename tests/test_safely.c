// Small files that must not get lost (src/core/safely.c): the old one stays until the new one is whole.
#include "../src/core/safely.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <string.h>

static int g_passed, g_failed;
#define CHECK(x) do { if (x) g_passed++; else { g_failed++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

static char g_path[300], g_beside[310];
static bool holds(const char *text) {
    char now[100] = "";
    FILE *f = safely_read(g_path);
    if (!f) return false;
    now[fread(now, 1, sizeof now - 1, f)] = 0;
    fclose(f);
    return !strcmp(now, text);
}
static bool write_it(const char *text) {
    Safely s;
    FILE *f = safely_begin(&s, g_path);
    if (!f) return false;
    fputs(text, f);
    return safely_end(&s);
}
static bool is_there(const char *path) { FILE *f = fopen(path, "r"); if (f) fclose(f); return f != NULL; }

int main(void) {
    snprintf(g_path, sizeof g_path, "%s/donuts.txt", plat_data_dir());
    snprintf(g_beside, sizeof g_beside, "%s.new", g_path);
    CHECK(!safely_read(g_path));
    CHECK(write_it("one") && holds("one") && !is_there(g_beside));
    CHECK(write_it("two") && holds("two") && !is_there(g_beside));

    Safely s;                                    // the app ends while it writes: the old one counts
    FILE *f = safely_begin(&s, g_path);
    CHECK(f != NULL);
    fputs("thr", f);
    fclose(f);
    CHECK(holds("two"));
    CHECK(write_it("three") && holds("three") && !is_there(g_beside));

    CHECK(rename(g_path, g_beside) == 0 && holds("three"));                   // it ends after the old one is gone
    CHECK(write_it("four") && holds("four") && !is_there(g_beside));

    f = fopen("/dev/full", "w");                 // the memory card is full: the old one stays
    CHECK(f != NULL);
    f = safely_begin(&s, g_path);
    fclose(f);
    s.f = fopen("/dev/full", "w");
    fputs("five", s.f);
    CHECK(!safely_end(&s) && holds("four") && !is_there(g_beside));
    printf("safely: %d passed, %d failed\n", g_passed, g_failed);
    return g_failed != 0;
}
