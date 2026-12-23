// The built-in server's content lookup (src/server/content.c) on the PC bench: files where they belong,
// misplaced ones, damaged ones, and the list of what the game asked for that was missing.
#include "../src/server/content.h"
#include "../src/core/log.h"
#include "../src/core/tidy.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static void put(const char *rel, bool whole) {
    char p[512];
    snprintf(p, sizeof p, "%s/%s", plat_data_dir(), rel);
    for (char *s = p + strlen(plat_data_dir()) + 1; *s; s++)
        if (*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(1); }
    fputs("some bytes", f);
    if (whole) { static const unsigned char end[22] = {'P', 'K', 5, 6}; fwrite(end, 1, sizeof end, f); }
    fclose(f);
}

static int count_lines(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) return 0;
    int n = 0, c;
    while ((c = fgetc(f)) != EOF) n += c == '\n';
    fclose(f);
    return n;
}

int main(void) {
    log_init(NULL);
    char out[512], rel[256], list[512];
    const char *cdn = "/netstorage/gameasset/direct/simpsons/";
    char url[512];
    put("dlc/DLCIndex.zip", true);
    put("dlc/4_69_A_X1/gamescripts-r1-AB.zip", true);
    put("dlc/copied/deeper/Menu-ipad3-r2-CD.zip", true);         // misplaced: wrong folders
    put("dlc/4_1_B_Y2/Broken-100-r3-EF.zip", false);             // damaged: no end record
    put("dlc/4_1_B_Y2/Twice-100-r4-GH.zip", false);              // damaged where it belongs ...
    put("dlc/elsewhere/twice-100-r4-gh.zip", true);              // ... and whole somewhere else (other case)

    snprintf(url, sizeof url, "%sdlc/DLCIndex.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_FOUND && strstr(out, "/dlc/DLCIndex.zip"));
    CHECK(!strcmp(rel, "dlc/DLCIndex.zip"));
    snprintf(url, sizeof url, "http://x.tstodlc.eamobile.com%s4_69_A_X1/gamescripts-r1-AB.zip?x=1", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_FOUND && strstr(out, "/dlc/4_69_A_X1/gamescripts"));
    snprintf(url, sizeof url, "%s4_33_Real_Z9/Menu-ipad3-r2-CD.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_FOUND && strstr(out, "/copied/deeper/Menu-ipad3"));
    snprintf(url, sizeof url, "%s4_1_B_Y2/Broken-100-r3-EF.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_DAMAGED);
    snprintf(url, sizeof url, "%s4_1_B_Y2/Twice-100-r4-GH.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_FOUND && strstr(out, "/elsewhere/"));
    snprintf(url, sizeof url, "%s4_9_None_Q1/Nothing-100-r5-IJ.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_MISSING);
    snprintf(url, sizeof url, "%s../../etc/passwd", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_MISSING);

    // an index is looked for only where it belongs, never by name elsewhere
    put("dlc/somewhere/DLCIndex-v4_69_X-r1-AA.zip", true);
    snprintf(url, sizeof url, "%sdlc/DLCIndex-v4_69_X-r1-AA.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_MISSING);
    snprintf(url, sizeof url, "%s4_33_Real_Z9/Menu-ipad3-r2-CD.zip", cdn);
    CHECK(content_find(url, out, sizeof out, rel, sizeof rel) == CONTENT_FOUND);

    // a package the game wants in the "25" size that the card has only as "100":
    // told apart, so the log can say so; a language word after the size does not matter
    put("dlc/4_7_2r1_FEB2014_Takedown_c0ac9bee/Shadows-100-r146180-0D2B882C.zip", true);
    put("dlc/4_9_Menus_Q1/Menu-ipad3-en-r7-ZZ.zip", true);
    content_rescan();                                            // (files added after the listing)
    char want[16], have[16];
    CHECK(content_other_size("4_7_2r1_FEB2014_Takedown_c0ac9bee/Shadows-25-r146180-0D2B882C.zip", want, sizeof want, have, sizeof have));
    CHECK(!strcmp(want, "25") && !strcmp(have, "100"));
    CHECK(content_other_size("4_9_Menus_Q1/Menu-iphone-en-r7-ZZ.zip", want, sizeof want, have, sizeof have));
    CHECK(!strcmp(want, "iphone") && !strcmp(have, "ipad3"));
    CHECK(!content_other_size("4_7_2r1_FEB2014_Takedown_c0ac9bee/Shadows-25-r999-0D2B882C.zip", want, sizeof want, have, sizeof have));
    CHECK(!content_other_size("4_69_A_X1/gamescripts-r1-AB.zip", want, sizeof want, have, sizeof have));   // no size word
    CHECK(!content_other_size("nothing", want, sizeof want, have, sizeof have));

    // the data folder tidied: old logs gone, logs/ and the guide there
    put("log.old.txt", false);
    put("dlc-download-log.old.txt", false);
    put("game.apk", false);
    tidy_data_folder(plat_data_dir());
    char p1[512], p2[512], p3[512], p4[512];
    snprintf(p1, sizeof p1, "%s/log.old.txt", plat_data_dir());
    snprintf(p2, sizeof p2, "%s/dlc-download-log.old.txt", plat_data_dir());
    snprintf(p3, sizeof p3, "%s/game.apk", plat_data_dir());
    snprintf(p4, sizeof p4, "%s/what-is-what.txt", plat_data_dir());
    struct stat st;
    CHECK(stat(p1, &st) != 0 && stat(p2, &st) != 0 && stat(p3, &st) == 0 && stat(p4, &st) == 0);
    put("logs/game-log.txt", false);                              // 0.1.7's log folder: emptied and gone
    tidy_data_folder(plat_data_dir());
    snprintf(p1, sizeof p1, "%s/logs", plat_data_dir());
    CHECK(stat(p1, &st) != 0);

    snprintf(list, sizeof list, "%s/missing-content.txt", plat_data_dir());
    remove(list);
    content_note_missing("4_9_None_Q1/Nothing-100-r5-IJ.zip");
    content_note_missing("4_1_B_Y2/Broken-100-r3-EF.zip");
    content_note_missing("4_9_None_Q1/Nothing-100-r5-IJ.zip");   // once only
    content_note_missing("../bad.zip");                           // never outside the data folder
    CHECK(count_lines(list) == 2);

    printf("content tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
