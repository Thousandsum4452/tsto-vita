// Bench test of the setup code against the user's APK: the zip reader and the manifest settings
// (compared with tools/make_init_meta.py's output when given as the second argument).
#include "../src/setup/zip.h"
#include "../src/setup/manifest.h"
#include "../src/core/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv) {
    log_init(NULL);
    if (argc < 2) return 2;
    Zip z;
    if (!zip_open(&z, argv[1])) { printf("FAIL: cannot open %s\n", argv[1]); return 1; }
    const ZipEntry *m = zip_find(&z, "AndroidManifest.xml"), *r = zip_find(&z, "resources.arsc");
    const ZipEntry *lib = zip_find(&z, "lib/armeabi-v7a/libNimble.so");
    if (!m || !r || !lib) { printf("FAIL: entries missing\n"); return 1; }
    size_t mn, rn;
    void *mx = zip_read(&z, m, &mn), *rx = zip_read(&z, r, &rn);
    char *meta = manifest_init_meta(mx, mn, rx, rn);
    int fails = 0;
    if (!meta) { printf("FAIL: no settings\n"); return 1; }
    if (argc > 2) {                               // compare with the Python tool's lines
        FILE *f = fopen(argv[2], "r");
        char line[1024];
        int n = 0;
        while (f && fgets(line, sizeof line, f)) {
            n++;
            if (!strstr(meta, line)) { printf("missing or different: %s", line); fails++; }
        }
        if (f) fclose(f);
        printf("%d reference lines compared\n", n);
    }
    if (!zip_extract(&z, lib, "/tmp/tsto-bench/setup-test/lib/libNimble.so", NULL, NULL)) { printf("FAIL: extract\n"); fails++; }
    zip_close(&z);
    printf("setup tests: %s\n", fails ? "FAILED" : "passed");
    return fails ? 1 : 0;
}
