// A memory card as slow as the user's Vita's, for the bench (bench/run.sh with SLOW_MS=8). There every look-up of a
// path and every folder entry takes 5 to 10 ms, so a start that touches thousands of files takes minutes; on a PC
// nobody notices. Linked with --wrap; how many look-ups each call makes is what the Vita's logs showed.
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static void wait_for_card(int lookups) {
    static int ms = -1;
    if (ms < 0) ms = getenv("SLOW_MS") ? atoi(getenv("SLOW_MS")) : 0;
    if (ms > 0) usleep((unsigned)(ms * lookups) * 1000u);
}

#define SLOW(ret, name, params, args, lookups) \
    ret __real_##name params; \
    ret __wrap_##name params { wait_for_card(lookups); return __real_##name args; }

SLOW(FILE *, fopen64, (const char *path, const char *mode), (path, mode), strncmp(path, "/dev/", 5) ? 2 : 0)
SLOW(int, __stat64_time64, (const char *path, void *st), (path, st), 1)
SLOW(DIR *, opendir, (const char *path), (path), 3)
SLOW(struct dirent *, readdir64, (DIR *d), (d), 1)
SLOW(int, mkdir, (const char *path, mode_t mode), (path, mode), 1)
SLOW(int, rmdir, (const char *path), (path), 1)
SLOW(int, remove, (const char *path), (path), 1)
SLOW(int, unlink, (const char *path), (path), 1)
SLOW(int, rename, (const char *from, const char *to), (from, to), 2)

int __real_open64(const char *path, int flags, ...);
int __wrap_open64(const char *path, int flags, mode_t mode) { wait_for_card(1); return __real_open64(path, flags, mode); }
