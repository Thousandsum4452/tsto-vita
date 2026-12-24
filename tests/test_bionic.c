// Bench test of the Android C-library stand-ins, called through the same symbol tables the game
// uses. Run: tests/run_bench.sh (builds for 32-bit ARM, runs under qemu-arm).
#include "../src/android/bionic.h"
#include "../src/android/vnet.h"
#include "../src/android/readfile.h"
#include "../src/android/savefiles.h"
#include "../src/core/log.h"
#include "../src/platform/platform.h"
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/stat.h>

static int g_fail, g_pass;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define GET(var, type, sym) __typeof__(type) var = (__typeof__(type))sym_lookup(sym); CHECK(var != NULL); if (!var) return

// ---- paths ------------------------------------------------------------------------------------------
static void test_paths(void) {
    char out[512], want[512];
    bionic_path(BIONIC_FILES_DIR "/a/../b/./c.txt", out, sizeof out);
    snprintf(want, sizeof want, "%s/app/files/b/c.txt", plat_data_dir());
    CHECK(!strcmp(out, want));
    bionic_path("/etc/hosts", out, sizeof out);
    snprintf(want, sizeof want, "%s/root/etc/hosts", plat_data_dir());
    CHECK(!strcmp(out, want));
    bionic_path("/../../../x", out, sizeof out);                 // can't climb out
    snprintf(want, sizeof want, "%s/root/x", plat_data_dir());
    CHECK(!strcmp(out, want));
    bionic_path(BIONIC_APK_PATH, out, sizeof out);
    snprintf(want, sizeof want, "%s/game.apk", plat_data_dir());
    CHECK(!strcmp(out, want));
}

// ---- files: open/write/read/stat/dir/fts/mmap/rename ------------------------------------------------------
static void test_files(void) {
    GET(mkdir_, int (*)(const char *, int), "mkdir");
    GET(open_, int (*)(const char *, int, int), "open");
    GET(write_, int (*)(int, const void *, size_t), "write");
    GET(read_, int (*)(int, void *, size_t), "read");
    GET(close_, int (*)(int), "close");
    GET(stat_, int (*)(const char *, void *), "stat");
    GET(rename_, int (*)(const char *, const char *), "rename");
    GET(errno_, int *(*)(void), "__errno");
    mkdir_("/data/data/" BIONIC_PACKAGE, 0755);
    mkdir_(BIONIC_FILES_DIR, 0755);
    mkdir_(BIONIC_FILES_DIR "/t", 0755);
    int fd = open_(BIONIC_FILES_DIR "/t/a.bin", 0x41 | 0x200, 0644);   // O_WRONLY|O_CREAT|O_TRUNC
    CHECK(fd >= 0);
    CHECK(write_(fd, "hello world", 11) == 11);
    close_(fd);
    unsigned char st[104];
    CHECK(stat_(BIONIC_FILES_DIR "/t/a.bin", st) == 0);
    int64_t size; memcpy(&size, st + 48, 8);
    uint32_t mode; memcpy(&mode, st + 16, 4);
    CHECK(size == 11);
    CHECK((mode & 0170000) == 0100000);
    CHECK(stat_(BIONIC_FILES_DIR "/t", st) == 0);
    memcpy(&mode, st + 16, 4);
    CHECK((mode & 0170000) == 0040000);
    CHECK(stat_(BIONIC_FILES_DIR "/t/nope", st) == -1 && *errno_() == B_ENOENT);
    // /dev/urandom (libc++'s random_device; the game aborts if it cannot open it)
    int rfd = open_("/dev/urandom", 0, 0);
    unsigned char rnd[32] = {0}, zero[32] = {0};
    CHECK(rfd >= 0 && read_(rfd, rnd, sizeof rnd) == (int)sizeof rnd && memcmp(rnd, zero, sizeof rnd) != 0);
    CHECK(close_(rfd) == 0);
    // rename onto an existing file replaces it (as on Android)
    fd = open_(BIONIC_FILES_DIR "/t/b.bin", 0x41 | 0x200, 0644); write_(fd, "old", 3); close_(fd);
    CHECK(rename_(BIONIC_FILES_DIR "/t/a.bin", BIONIC_FILES_DIR "/t/b.bin") == 0);
    char buf[32] = {0};
    fd = open_(BIONIC_FILES_DIR "/t/b.bin", 0, 0);
    CHECK(read_(fd, buf, sizeof buf) == 11 && !memcmp(buf, "hello world", 11));
    close_(fd);

    // stdio through the stand-ins
    GET(fopen_, FILE *(*)(const char *, const char *), "fopen");
    GET(fprintf_, int (*)(FILE *, const char *, ...), "fprintf");
    GET(fclose_, int (*)(FILE *), "fclose");
    GET(sF, unsigned char *, "__sF");
    FILE *f = fopen_(BIONIC_FILES_DIR "/t/c.txt", "w");
    CHECK(f != NULL);
    fprintf_(f, "n=%d s=%s\n", 42, "x");
    fclose_(f);
    fprintf_((FILE *)(sF + 84 * 2), "this line goes to the log as stderr (%d)\n", 7);
    fd = open_(BIONIC_FILES_DIR "/t/c.txt", 0, 0);
    memset(buf, 0, sizeof buf);
    CHECK(read_(fd, buf, sizeof buf) == 9 && !strcmp(buf, "n=42 s=x\n"));
    close_(fd);

    // directory listing
    GET(opendir_, void *(*)(const char *), "opendir");
    GET(readdir_, unsigned char *(*)(void *), "readdir");
    GET(closedir_, int (*)(void *), "closedir");
    void *d = opendir_(BIONIC_FILES_DIR "/t");
    CHECK(d != NULL);
    int files = 0;
    for (unsigned char *e; d && (e = readdir_(d));) if (e[18] == 8) files++;   // d_type DT_REG
    if (d) closedir_(d);
    CHECK(files == 2);

    // fts: walk the tree
    GET(fts_open_, void *(*)(char *const *, int, void *), "fts_open");
    GET(fts_read_, unsigned char *(*)(void *), "fts_read");
    GET(fts_close_, int (*)(void *), "fts_close");
    mkdir_(BIONIC_FILES_DIR "/t/sub", 0755);
    fd = open_(BIONIC_FILES_DIR "/t/sub/d.txt", 0x41, 0644); close_(fd);
    char *roots[] = {(char *)BIONIC_FILES_DIR "/t", NULL};
    void *fts = fts_open_(roots, 0x14, NULL);
    int pre = 0, post = 0, nf = 0, maxlevel = 0;
    for (unsigned char *e; (e = fts_read_(fts));) {
        unsigned short info; short level;
        memcpy(&info, e + 58, 2); memcpy(&level, e + 56, 2);
        if (info == 1) pre++; else if (info == 6) post++; else if (info == 8) nf++;
        if (level > maxlevel) maxlevel = level;
    }
    fts_close_(fts);
    CHECK(pre == 2 && post == 2 && nf == 3 && maxlevel == 2);

    // mmap a file
    GET(mmap_, void *(*)(void *, size_t, int, int, int, long), "mmap");
    GET(munmap_, int (*)(void *, size_t), "munmap");
    fd = open_(BIONIC_FILES_DIR "/t/b.bin", 0, 0);
    char *m = mmap_(NULL, 11, 1, 2, fd, 0);
    CHECK(m != (void *)-1 && !memcmp(m, "hello world", 11));
    CHECK(munmap_(m, 11) == 0);
    close_(fd);
}

// ---- time --------------------------------------------------------------------------------------------
typedef struct { int sec, min, hour, mday, mon, year, wday, yday, isdst; long gmtoff; const char *zone; } BTm;
static void test_time(void) {
    GET(gmtime_r_, BTm *(*)(const int32_t *, BTm *), "gmtime_r");
    GET(mktime_, int32_t (*)(BTm *), "mktime");
    GET(localtime_r_, BTm *(*)(const int32_t *, BTm *), "localtime_r");
    GET(time_, int32_t (*)(int32_t *), "time");
    // compare our calendar with the host's over many dates
    int bad = 0;
    for (int64_t t = -86400LL * 400; t < 2000000000LL; t += 86400LL * 37 + 3601) {
        int32_t t32 = (int32_t)t;
        BTm b;
        gmtime_r_(&t32, &b);
        time_t ht = t32;
        struct tm h;
        gmtime_r(&ht, &h);
        if (b.sec != h.tm_sec || b.min != h.tm_min || b.hour != h.tm_hour || b.mday != h.tm_mday || b.mon != h.tm_mon ||
            b.year != h.tm_year || b.wday != h.tm_wday || b.yday != h.tm_yday) bad++;
        BTm l;
        localtime_r_(&t32, &l);
        if (mktime_(&l) != t32) bad++;
    }
    CHECK(bad == 0);
    int32_t now = time_(NULL);
    bionic_set_clock_offset_ms(3600 * 1000);
    CHECK(time_(NULL) - now >= 3600 && time_(NULL) - now <= 3601);
    bionic_set_clock_offset_ms(0);
    typedef SFP double (*difftime_t)(int32_t, int32_t);
    GET(difftime_, difftime_t, "difftime");
    CHECK(difftime_(10, 4) == 6.0);
}

// ---- maths: the game's calling convention ----------------------------------------------------------
// The console was in standby: the clock the game measures its jobs by goes on
extern int64_t bench_later_us;                   // how far the bench's real clock is ahead
static void test_sleep(void) {
    GET(gettime_, int (*)(int, int32_t *), "clock_gettime");
    int32_t a[2], b[2];
    CHECK(bionic_notice_sleep() == 0 && bionic_notice_sleep() == 0);
    gettime_(1, a);
    bench_later_us += 3 * 3600 * (int64_t)1000000 + 200000;
    CHECK(bionic_notice_sleep() == 3 * 3600 && bionic_notice_sleep() == 0);
    gettime_(1, b);
    CHECK(b[0] - a[0] >= 3 * 3600 && b[0] - a[0] <= 3 * 3600 + 2);
    bench_later_us += 1500000;                   // a short hiccup is none
    CHECK(bionic_notice_sleep() == 0);
    gettime_(1, a);
    CHECK(a[0] - b[0] <= 1);
    bench_later_us = 0;                          // the clock was set back: time never does that for the game
    CHECK(bionic_notice_sleep() == 0);
    gettime_(1, b);
    CHECK(b[0] >= a[0] && b[0] - a[0] <= 1);
    CHECK(bionic_days(1970, 1, 1) == 0 && bionic_days(2000, 3, 1) - bionic_days(2000, 2, 28) == 2 && bionic_days(2023, 12, 6) * 86400 == 1701820800);
}

static void test_math(void) {
    typedef SFP float (*f2)(float, float);
    typedef SFP double (*d1)(double);
    typedef SFP void (*scf)(float, float *, float *);
    typedef SFP double (*atof_t)(const char *);
    GET(powf_, f2, "powf");
    GET(floor_, d1, "floor");
    GET(sincosf_, scf, "sincosf");
    GET(atof_, atof_t, "atof");
    CHECK(powf_(2.0f, 10.0f) == 1024.0f);
    CHECK(floor_(-1.5) == -2.0);
    float s, c;
    sincosf_(0.0f, &s, &c);
    CHECK(s == 0.0f && c == 1.0f);
    CHECK(atof_("2.5") == 2.5);
}

// ---- setjmp / longjmp ----------------------------------------------------------------------------------
static int (*g_setjmp)(void *);
static void (*g_longjmp)(void *, int);
static unsigned char g_jb[256];
static void __attribute__((noinline)) jump_back(int v) { g_longjmp(g_jb, v); }
static void test_setjmp(void) {
    g_setjmp = (int (*)(void *))sym_lookup("setjmp");
    g_longjmp = (void (*)(void *, int))sym_lookup("longjmp");
    CHECK(g_setjmp && g_longjmp);
    volatile int count = 0;
    int r = g_setjmp(g_jb);
    count++;
    if (r == 0) jump_back(5);
    CHECK(r == 5 && count == 2);
    count = 0;
    r = g_setjmp(g_jb);
    count++;
    if (r == 0) jump_back(0);                     // longjmp(.., 0) returns 1
    CHECK(r == 1 && count == 2);
}

// ---- threads and locks ------------------------------------------------------------------------------------
static uint32_t g_mtx = 0, g_rec = 0x4000, g_cond = 0;
static int g_counter;
static int (*p_lock)(uint32_t *), (*p_unlock)(uint32_t *);
static void *worker(void *arg) {
    for (int i = 0; i < 20000; i++) { p_lock(&g_mtx); g_counter++; p_unlock(&g_mtx); }
    return arg;
}
// Threads nobody waits for: more, one after the other, than there is room for if their stacks stayed. And one that is
// waited for after it has ended, whose own values were cleaned up by then; threads know their own number.
static int g_ran, g_cleaned;
static uint32_t (*p_self)(void);
static int (*p_setspecific)(uint32_t, const void *);
static uint32_t g_key, g_seen;
static void *forgotten(void *arg) { __atomic_add_fetch(&g_ran, 1, __ATOMIC_ACQ_REL); return arg; }
static void cleans(void *v) { plat_sleep_ms(20); g_cleaned += (int)(intptr_t)v; }
static void *with_value(void *arg) { g_seen = p_self(); p_setspecific(g_key, (void *)(intptr_t)3); return arg; }
static void test_thread_ends(void) {
    GET(create_, int (*)(uint32_t *, const void *, void *(*)(void *), void *), "pthread_create");
    GET(join_, int (*)(uint32_t, void **), "pthread_join");
    GET(detach_, int (*)(uint32_t), "pthread_detach");
    GET(key_, int (*)(uint32_t *, void (*)(void *)), "pthread_key_create");
    p_self = (uint32_t (*)(void))sym_lookup("pthread_self");
    p_setspecific = (int (*)(uint32_t, const void *))sym_lookup("pthread_setspecific");
    uint32_t t;
    int made = 0;
    for (int i = 0; i < 5000; i++) {             // 5000 stacks of 1 MB are more than there are addresses
        made += create_(&t, NULL, forgotten, NULL) == 0;
        while (__atomic_load_n(&g_ran, __ATOMIC_ACQUIRE) < made) sched_yield();
    }
    CHECK(made == 5000 && g_ran == 5000);
    CHECK(key_(&g_key, cleans) == 0);
    void *ret = NULL;
    CHECK(create_(&t, NULL, with_value, (void *)(intptr_t)7) == 0 && join_(t, &ret) == 0);
    CHECK(ret == (void *)(intptr_t)7 && g_cleaned == 3 && g_seen == t);
    CHECK(join_(t, &ret) == B_ESRCH && detach_(t) == B_ESRCH);
    CHECK(create_(&t, NULL, with_value, NULL) == 0 && detach_(t) == 0);
    CHECK(join_(t, &ret) != 0 && p_self() != t);
    plat_sleep_ms(200);
    CHECK(g_cleaned == 6 && detach_(t) == B_ESRCH);
}

// The files the game reads (readfile.c), against the C library's own reading of the same file
static void test_reading(void) {
    GET(fopen_, FILE *(*)(const char *, const char *), "fopen");
    GET(fclose_, int (*)(FILE *), "fclose");
    GET(fread_, size_t (*)(void *, size_t, size_t, FILE *), "fread");
    GET(fseek_, int (*)(FILE *, long, int), "fseek");
    GET(ftell_, long (*)(FILE *), "ftell");
    GET(feof_, int (*)(FILE *), "feof");
    GET(fgetc_, int (*)(FILE *), "fgetc");
    GET(fgets_, char *(*)(char *, int, FILE *), "fgets");
    enum { SIZE = 300000 };
    char host[512];
    bionic_path(BIONIC_FILES_DIR "/t/big.bin", host, sizeof host);
    static unsigned char all[SIZE], a[70000], b[70000];
    unsigned seed = 5;
    for (int i = 0; i < SIZE; i++) all[i] = (unsigned char)(rand_r(&seed) >> 7);
    FILE *w = fopen(host, "wb");
    fwrite(all, 1, SIZE, w);
    fclose(w);
    FILE *f = fopen_(BIONIC_FILES_DIR "/t/big.bin", "rb"), *g = fopen(host, "rb"), *f2 = fopen_(BIONIC_FILES_DIR "/t/big.bin", "r");
    CHECK(f && g && f2 && rf_is(f) && !rf_is(g));
    int wrong = 0;
    for (int i = 0; i < 20000; i++) {
        long at = rand_r(&seed) % (SIZE + 1000);
        size_t n = (size_t)(rand_r(&seed) % (i % 50 ? 200 : 70000)), size = i % 3 ? 1 : 1 + (size_t)rand_r(&seed) % 9;
        if (i % 4) { fseek_(f, at, SEEK_SET); fseek(g, at, SEEK_SET); }      // else: goes on where it was
        else if (i % 8 == 0) { fseek_(f, -at, SEEK_END); fseek(g, -at, SEEK_END); }
        size_t x = fread_(a, size, n / size, f), y = fread(b, size, n / size, g);
        wrong += x != y || memcmp(a, b, x * size) || ftell_(f) != ftell(g) || !feof_(f) != !feof(g);
        if (i % 5 == 0) wrong += fgetc_(f) != fgetc(g);
        if (i % 7 == 0) { fseek_(f2, at, SEEK_SET); x = fread_(a, 1, 40, f2); wrong += at < SIZE && memcmp(a, all + at, x); }
    }
    CHECK(wrong == 0);
    fclose_(f);
    fclose_(f2);
    fclose(g);
    CHECK(!rf_is(f));
    FILE *t = fopen(host, "w");
    fputs("one\ntwo", t);
    fclose(t);
    f = fopen_(BIONIC_FILES_DIR "/t/big.bin", "r");
    char line[16];
    CHECK(fgets_(line, 16, f) && !strcmp(line, "one\n") && fgets_(line, 16, f) && !strcmp(line, "two") && !fgets_(line, 16, f) && feof_(f));
    fclose_(f);
    CHECK(!fopen_(BIONIC_FILES_DIR "/t/not-there", "rb"));

    // Package files in play: kept in pieces of 16 KB; what is read is right all the same, also after a change
    enum { MANY = 20, EACH = 290000 };
    char part[MANY][540];
    FILE *p[MANY];
    for (int i = 0; i < MANY; i++) {
        snprintf(part[i], sizeof part[i], "%s-%d", host, i);
        FILE *o = fopen(part[i], "wb");
        fwrite(all + i, 1, EACH, o);
        fclose(o);
    }
    rf_in_play();
    for (int i = 0; i < MANY; i++) p[i] = rf_open_content(i, part[i], EACH);
    unsigned before = rf_card_time().reads;
    for (int i = 0; i < 500; i++) { long at = rand_r(&seed) % (EACH - 100); fseek_(p[3], at, SEEK_SET); wrong += fread_(a, 1, 100, p[3]) != 100 || memcmp(a, all + 3 + at, 100); }
    CHECK(rf_card_time().reads <= before + 18);  // (it is 18 pieces long)
    // small things from all of them in turn, again and again: read once, and then no more
    for (int round = 0; round < 5; round++) {
        if (round == 1) before = rf_card_time().reads;
        for (int i = 0; i < MANY; i++) for (long at = 1000; at < EACH; at += 90000) { fseek_(p[i], at, SEEK_SET); wrong += fread_(a, 1, 3000, p[i]) != 3000 || memcmp(a, all + i + at, 3000); }
    }
    CHECK(rf_card_time().reads == before && wrong == 0);
    CHECK(rf_give_way() && !rf_give_way());
    for (int i = 0; i < 2000; i++) {
        int k = rand_r(&seed) % MANY;
        long at = rand_r(&seed) % EACH;
        size_t want = (size_t)(rand_r(&seed) % 30000), can = want < (size_t)(EACH - at) ? want : (size_t)(EACH - at);
        fseek_(p[k], at, SEEK_SET);
        wrong += fread_(a, 1, want, p[k]) != can || memcmp(a, all + k + at, can);
    }
    CHECK(wrong == 0);
    fseek_(p[3], 0, SEEK_SET);
    fread_(a, 1, 10, p[3]);
    FILE *o = fopen(part[3], "r+b");
    fwrite("changed!", 1, 8, o);
    fclose(o);
    rf_forget(3);
    fseek_(p[3], 0, SEEK_SET);
    CHECK(fread_(a, 1, 8, p[3]) == 8 && !memcmp(a, "changed!", 8));
    for (int i = 0; i < MANY; i++) { fclose_(p[i]); remove(part[i]); }

    // A file that is written in memory: right when it grows, and nothing at all when there was no memory for it
    FILE *n = rf_new();
    for (int i = 0; i < 1000; i++) wrong += rf_write(n, all + i * 300, 300) != 300;
    size_t size = 0;
    char *whole = rf_take(n, &size);
    CHECK(size == 300000 && whole && !memcmp(whole, all, size) && !wrong);
    heap_give(whole);
    rf_close(n);
}

// More packages than stay open on the card, read by the game and by threads of ours at the same time
enum { PACKS = 130, PACK = 50000 };
static struct { char path[540]; } g_pack[PACKS];
static const uint8_t *g_all;
static void *read_packs(void *arg) {
    unsigned seed = (unsigned)(uintptr_t)arg, wrong = 0;
    static __thread uint8_t a[20000];
    for (int i = 0; i < 4000; i++) {
        const int k = rand_r(&seed) % PACKS;
        const uint32_t n = 1 + (uint32_t)rand_r(&seed) % (i % 50 ? 3000 : sizeof a), at = (uint32_t)rand_r(&seed) % (PACK - n);
        FILE *f = rf_open_content(1000 + k, g_pack[k].path, PACK);
        RfPackage package;
        if (i % 3) { rf_seek(f, (long)at, SEEK_SET); wrong += rf_read(f, a, n) != n; rf_close(f); }
        else { wrong += !rf_package(f, &package); rf_close(f); wrong += !rf_read_package(&package, at, a, n, i % 2); }
        wrong += memcmp(a, g_all + k * 7 + at, n) != 0;
        if (i % 500 == 0) rf_give_way();
    }
    return (void *)(uintptr_t)wrong;
}
static void test_packages_together(void) {
    static uint8_t all[PACK + PACKS * 7];
    unsigned seed = 5;
    for (size_t i = 0; i < sizeof all; i++) all[i] = (uint8_t)rand_r(&seed);
    g_all = all;
    for (int i = 0; i < PACKS; i++) {
        snprintf(g_pack[i].path, sizeof g_pack[i].path, "%s/pack-%d", plat_data_dir(), i);
        FILE *o = fopen(g_pack[i].path, "wb");
        fwrite(all + i * 7, 1, PACK, o);
        fclose(o);
    }
    rf_in_play();
    pthread_t t[4];
    for (uintptr_t i = 0; i < 4; i++) pthread_create(&t[i], NULL, read_packs, (void *)(i + 1));
    for (int i = 0; i < 4; i++) { void *wrong; pthread_join(t[i], &wrong); CHECK(wrong == NULL); }
    // what was opened stays open
    const unsigned before = rf_card_time().opens;
    for (int round = 0; round < 3; round++) for (int k = 0; k < 60; k++) {
        uint8_t b[16];
        FILE *f = rf_open_content(1000 + k, g_pack[k].path, PACK);
        rf_give_way();
        CHECK(rf_read(f, b, 16) == 16 && !memcmp(b, all + k * 7, 16));
        rf_close(f);
    }
    CHECK(rf_card_time().opens <= before + 60);
    for (int i = 0; i < PACKS; i++) { rf_forget(1000 + i); remove(g_pack[i].path); }
}

static int g_once_runs;
static void once_fn(void) { g_once_runs++; }
// The files the game writes itself: answered from memory, written by a thread of ours (savefiles.c)
static void test_own_files(void) {
    GET(mkdir_, int (*)(const char *, int), "mkdir");
    GET(stat_, int (*)(const char *, void *), "stat");
    GET(access_, int (*)(const char *, int), "access");
    GET(remove_, int (*)(const char *), "remove");
    GET(unlink_, int (*)(const char *), "unlink");
    GET(rename_, int (*)(const char *, const char *), "rename");
    GET(open_, int (*)(const char *, int, int), "open");
    GET(read_, int (*)(int, void *, size_t), "read");
    GET(close_, int (*)(int), "close");
    GET(fopen_, FILE *(*)(const char *, const char *), "fopen");
    GET(fclose_, int (*)(FILE *), "fclose");
    GET(fread_, size_t (*)(void *, size_t, size_t, FILE *), "fread");
    GET(fwrite_, size_t (*)(const void *, size_t, size_t, FILE *), "fwrite");
    GET(fputs_, int (*)(const char *, FILE *), "fputs");
    GET(fprintf_, int (*)(FILE *, const char *, ...), "fprintf");
    GET(fseek_, int (*)(FILE *, long, int), "fseek");
    GET(ftell_, long (*)(FILE *), "ftell");
    GET(opendir_, void *(*)(const char *), "opendir");
    GET(readdir_, void *(*)(void *), "readdir");
    GET(closedir_, int (*)(void *), "closedir");
    GET(errno_, int *(*)(void), "__errno");
#define SAVE BIONIC_FILES_DIR "/save"
    char host[512], got[200];
    unsigned char st[104];
    int64_t size;
    struct stat hs;
    mkdir_("/data/data/" BIONIC_PACKAGE, 0755);
    mkdir_(BIONIC_FILES_DIR, 0755);
    mkdir_(SAVE, 0755);
    bionic_path(SAVE "/one", host, sizeof host);
#define SAYS(path, text) do { FILE *f_ = fopen_(path, "r"); memset(got, 0, sizeof got); \
        CHECK(f_ && fread_(got, 1, sizeof got - 1, f_) == strlen(text) && !strcmp(got, text)); if (f_) fclose_(f_); } while (0)

    // not there: the card is asked once
    CHECK(!fopen_(SAVE "/one", "r") && *errno_() == 2);
    unsigned opens = rf_card_time().opens;
    *errno_() = 0;
    CHECK(!fopen_(SAVE "/one", "rb") && *errno_() == 2 && rf_card_time().opens == opens);
    CHECK(stat_(SAVE "/one", st) == -1 && *errno_() == 2 && access_(SAVE "/one", 0) == -1 && remove_(SAVE "/one") == -1 && *errno_() == 2);
    // written: there at once, and on the card a little later
    FILE *f = fopen_(SAVE "/one", "w");
    CHECK(f && fputs_("hello world", f) >= 0 && fprintf_(f, " %d", 42) == 3 && ftell_(f) == 14 && fseek_(f, 0, SEEK_SET) == 0 && fwrite_("J", 1, 1, f) == 1);
    CHECK(f && fclose_(f) == 0);
    SAYS(SAVE "/one", "Jello world 42");
    CHECK(stat_(SAVE "/one", st) == 0);
    memcpy(&size, st + 48, 8);
    int32_t when;
    memcpy(&when, st + 80, 4);
    CHECK(size == 14 && (st[17] & 0xf0) == 0x80 && llabs((long long)when - (long long)time(NULL)) < 10);
    CHECK(rf_card_time().opens == opens);
    CHECK(sf_flush(5000) && stat(host, &hs) == 0 && hs.st_size == 14);
    // added to, by another way of opening; read and written at once
    f = fopen_(SAVE "/one", "a");
    CHECK(f && fputs_("!", f) >= 0 && fclose_(f) == 0);
    SAYS(SAVE "/one", "Jello world 42!");
    f = fopen_(SAVE "/one", "wb+");
    memset(got, 0, sizeof got);
    CHECK(f && fputs_("both ways", f) >= 0 && fseek_(f, 5, SEEK_SET) == 0 && fread_(got, 1, 10, f) == 4 && !strcmp(got, "ways") && fclose_(f) == 0);
    SAYS(SAVE "/one", "both ways");
    // another name for it; the old one is gone, also when it was just written
    f = fopen_(SAVE "/one", "w");
    CHECK(f && fputs_("moves", f) >= 0 && fclose_(f) == 0 && rename_(SAVE "/one", SAVE "/two") == 0);
    CHECK(!fopen_(SAVE "/one", "r"));
    SAYS(SAVE "/two", "moves");
    // a folder's list has what was just written, and not what was just deleted
    f = fopen_(SAVE "/three", "w");
    CHECK(f && fclose_(f) == 0 && unlink_(SAVE "/two") == 0 && !fopen_(SAVE "/two", "r"));
    void *d = opendir_(SAVE), *e;
    bool two = false, three = false;
    while (d && (e = readdir_(d))) { two |= !strcmp((char *)e + 19, "two"); three |= !strcmp((char *)e + 19, "three"); }
    CHECK(d && three && !two);
    if (d) closedir_(d);
    SAYS(SAVE "/three", "");
    // by its number, too: with what is in it now
    f = fopen_(SAVE "/three", "w");
    CHECK(f && fputs_("by number", f) >= 0 && fclose_(f) == 0);
    int fd = open_(SAVE "/three", 0, 0);
    memset(got, 0, sizeof got);
    CHECK(fd >= 0 && read_(fd, got, 100) == 9 && !strcmp(got, "by number") && close_(fd) == 0);
    // a big one, as a late town is; read right after it, and cut into pieces
    enum { BIG = 3000000 };
    char *big = malloc(BIG), *back = malloc(BIG);
    for (int i = 0; i < BIG; i++) big[i] = (char)(i * 7 >> 3);
    f = fopen_(SAVE "/big", "wb");
    CHECK(f && fwrite_(big, 1, 1000, f) == 1000 && fwrite_(big + 1000, 1, BIG - 1000, f) == BIG - 1000 && fclose_(f) == 0);
    f = fopen_(SAVE "/big", "rb");
    CHECK(f && fread_(back, 1, BIG, f) == BIG && !memcmp(big, back, BIG));
    if (f) fclose_(f);
    free(back);
    // the same file again and again: the last one counts
    for (int i = 0; i < 40; i++) { f = fopen_(SAVE "/again", "w"); if (f) { fprintf_(f, "%d", i); fwrite_(big, 1, (size_t)i * 1000, f); fclose_(f); } }
    f = fopen_(SAVE "/again", "w");
    CHECK(f && fputs_("last", f) >= 0 && fclose_(f) == 0);
    SAYS(SAVE "/again", "last");
    bionic_path(SAVE "/again", host, sizeof host);
    CHECK(sf_flush(5000) && stat(host, &hs) == 0 && hs.st_size == 4);
    free(big);
    // what the app itself does to one of them is seen
    f = fopen(host, "wb");
    if (f) { fputs("ours", f); fclose(f); }
    bionic_file_changed(host);
    SAYS(SAVE "/again", "ours");
    bionic_file_changed(host);
    remove(host);
    CHECK(!fopen_(SAVE "/again", "r"));
    // a file that wasn't there becomes a folder
    CHECK(!fopen_(BIONIC_FILES_DIR "/later", "r") && mkdir_(BIONIC_FILES_DIR "/later", 0755) == 0 && stat_(BIONIC_FILES_DIR "/later", st) == 0 && (st[17] & 0xf0) == 0x40);
    CHECK(remove_(BIONIC_FILES_DIR "/later") == 0 && stat_(BIONIC_FILES_DIR "/later", st) == -1);
    // only the game's own folder and its saves
    CHECK(sf_is("x/app/files/a") && sf_is("x/app/files/save/a") && !sf_is("x/app/files/dlc/a") && !sf_is("x/app/files/save/a/b") && !sf_is("x/app/other/a") && !sf_is("x/app/files/"));
}

static void test_threads(void) {
    GET(create_, int (*)(uint32_t *, const void *, void *(*)(void *), void *), "pthread_create");
    GET(join_, int (*)(uint32_t, void **), "pthread_join");
    p_lock = (int (*)(uint32_t *))sym_lookup("pthread_mutex_lock");
    p_unlock = (int (*)(uint32_t *))sym_lookup("pthread_mutex_unlock");
    GET(trylock_, int (*)(uint32_t *), "pthread_mutex_trylock");
    uint32_t t[4];
    for (int i = 0; i < 4; i++) CHECK(create_(&t[i], NULL, worker, (void *)(intptr_t)i) == 0);
    for (int i = 0; i < 4; i++) { void *ret; join_(t[i], &ret); CHECK(ret == (void *)(intptr_t)i); }
    CHECK(g_counter == 80000);
    // the recursive static initializer really makes a recursive mutex
    CHECK(p_lock(&g_rec) == 0 && trylock_(&g_rec) == 0);
    p_unlock(&g_rec); p_unlock(&g_rec);
    // a timed wait with nobody signalling times out with Android's ETIMEDOUT
    GET(timedwait_, int (*)(uint32_t *, uint32_t *, const int32_t *), "pthread_cond_timedwait");
    GET(gtod_, int (*)(int32_t *, void *), "gettimeofday");
    int32_t tv[2];
    gtod_(tv, NULL);
    int32_t abst[2] = { tv[0], tv[1] * 1000 + 50 * 1000000 };
    if (abst[1] >= 1000000000) { abst[0]++; abst[1] -= 1000000000; }
    p_lock(&g_mtx);
    CHECK(timedwait_(&g_cond, &g_mtx, abst) == B_ETIMEDOUT);
    p_unlock(&g_mtx);
    // A signal for a condition that was never waited on, or was destroyed, leaves the game's memory alone
    GET(signal_, int (*)(uint32_t *), "pthread_cond_signal");
    GET(broadcast_, int (*)(uint32_t *), "pthread_cond_broadcast");
    GET(cinit_, int (*)(uint32_t *, const void *), "pthread_cond_init");
    GET(cdestroy_, int (*)(uint32_t *), "pthread_cond_destroy");
    uint32_t c1 = 0, c2 = 0x12345678u, c3 = 0, c4 = 0;
    CHECK(signal_(&c1) == 0 && c1 == 0 && broadcast_(&c2) == 0 && c2 == 0x12345678u);
    CHECK(cinit_(&c3, NULL) == 0 && c3 != 0 && signal_(&c3) == 0);
    uint32_t was = c3;
    CHECK(cdestroy_(&c3) == 0 && c3 == 0 && signal_(&c3) == 0 && c3 == 0);
    CHECK(cinit_(&c4, NULL) == 0 && c4 != was);           // not used again at once: a late signal may be under way
    CHECK(cdestroy_(&c4) == 0);
    plat_sleep_ms(1100);
    CHECK(cinit_(&c4, NULL) == 0 && c4 == was);           // a second later it is
    CHECK(cdestroy_(&c4) == 0);

    // pthread_once runs once
    GET(once_, int (*)(int *, void (*)(void)), "pthread_once");
    static int once = 0;
    once_(&once, once_fn); once_(&once, once_fn);
    CHECK(g_once_runs == 1);
}

// Locks under load: never two inside at once, nobody sleeps for ever, and a lock's memory may go the moment it is free
enum { BUSY_THREADS = 8, LOCKS = 40, ROUNDS = 4000 };
typedef struct { uint32_t lock; int users; char rest[24]; } Shared;
static struct {
    uint32_t normal[LOCKS], recursive, box_lock, not_empty, not_full;
    int rw[10], inside[LOCKS + 1], reading, writing, box, put, taken, bad;
    Shared *shared[200];
} g_load;
static int (*p_rdlock)(int *), (*p_wrlock)(int *), (*p_rwunlock)(int *), (*p_wait)(uint32_t *, uint32_t *), (*p_signal)(uint32_t *), (*p_destroy)(uint32_t *);

static void in_and_out(uint32_t *lock, int which, unsigned r) {
    p_lock(lock);
    if (g_load.inside[which]++) g_load.bad++;
    if (r % 7 == 0) sched_yield();
    g_load.inside[which]--;
    p_unlock(lock);
}
static void *busy(void *arg) {
    unsigned r = 1 + (unsigned)(uintptr_t)arg;
    for (int i = 0; i < ROUNDS; i++) {
        r = r * 1103515245u + 12345u;
        int k = (int)(r >> 16) % (i & 1 ? 3 : LOCKS);
        in_and_out(&g_load.normal[k], k, r >> 8);
        p_lock(&g_load.recursive);                                          // twice, the inner time through the same function
        in_and_out(&g_load.recursive, LOCKS, r >> 9);
        p_unlock(&g_load.recursive);
        if (r >> 20 & 7) {
            p_rdlock(g_load.rw);
            __atomic_add_fetch(&g_load.reading, 1, __ATOMIC_SEQ_CST);
            if (__atomic_load_n(&g_load.writing, __ATOMIC_SEQ_CST)) g_load.bad++;
            __atomic_sub_fetch(&g_load.reading, 1, __ATOMIC_SEQ_CST);
        } else {
            p_wrlock(g_load.rw);
            if (__atomic_add_fetch(&g_load.writing, 1, __ATOMIC_SEQ_CST) != 1 || __atomic_load_n(&g_load.reading, __ATOMIC_SEQ_CST)) g_load.bad++;
            __atomic_sub_fetch(&g_load.writing, 1, __ATOMIC_SEQ_CST);
        }
        p_rwunlock(g_load.rw);
    }
    for (int i = 0; i < 200; i++) {                                         // the last one out frees it
        Shared *s = g_load.shared[i];
        p_lock(&s->lock);
        int left = --s->users;
        p_unlock(&s->lock);
        if (!left) { p_destroy(&s->lock); memset(s, 0xee, sizeof *s); free(s); }
    }
    for (int i = 0; i < ROUNDS; i++) {                                      // half of them put things into a box for three, the others take them out
        p_lock(&g_load.box_lock);
        if ((uintptr_t)arg & 1) {
            while (g_load.box == 3) p_wait(&g_load.not_full, &g_load.box_lock);
            g_load.box++, g_load.put++;
            p_signal(&g_load.not_empty);
        } else {
            while (!g_load.box) p_wait(&g_load.not_empty, &g_load.box_lock);
            g_load.box--, g_load.taken++;
            p_signal(&g_load.not_full);
        }
        p_unlock(&g_load.box_lock);
    }
    return NULL;
}
static uint32_t g_checked = 0x8000;
static void *unlocks_anothers(void *arg) { *(int *)arg = p_unlock(&g_checked); return NULL; }
static void test_locks_under_load(void) {
    GET(create_, int (*)(uint32_t *, const void *, void *(*)(void *), void *), "pthread_create");
    GET(join_, int (*)(uint32_t, void **), "pthread_join");
    GET(init_, int (*)(uint32_t *, const int *), "pthread_mutex_init");
    p_rdlock = (int (*)(int *))sym_lookup("pthread_rwlock_rdlock");
    p_wrlock = (int (*)(int *))sym_lookup("pthread_rwlock_wrlock");
    p_rwunlock = (int (*)(int *))sym_lookup("pthread_rwlock_unlock");
    p_wait = (int (*)(uint32_t *, uint32_t *))sym_lookup("pthread_cond_wait");
    p_signal = (int (*)(uint32_t *))sym_lookup("pthread_cond_signal");
    p_destroy = (int (*)(uint32_t *))sym_lookup("pthread_mutex_destroy");
    const int recursive = 1;
    CHECK(init_(&g_load.recursive, &recursive) == 0 && init_(&g_load.box_lock, NULL) == 0);
    for (int i = 0; i < 200; i++) { g_load.shared[i] = calloc(1, sizeof(Shared)); g_load.shared[i]->users = BUSY_THREADS; }
    uint32_t t[BUSY_THREADS];
    for (int i = 0; i < BUSY_THREADS; i++) CHECK(create_(&t[i], NULL, busy, (void *)(intptr_t)i) == 0);
    for (int i = 0; i < BUSY_THREADS; i++) join_(t[i], NULL);
    CHECK(!g_load.bad && !g_load.box && g_load.put == ROUNDS * BUSY_THREADS / 2 && g_load.taken == g_load.put);
    // an error-checking mutex knows its owner
    int of_another = 0;
    CHECK(p_lock(&g_checked) == 0 && p_lock(&g_checked) == B_EDEADLK);
    create_(&t[0], NULL, unlocks_anothers, &of_another);
    join_(t[0], NULL);
    CHECK(of_another == B_EPERM && p_unlock(&g_checked) == 0 && p_unlock(&g_checked) == B_EPERM);
    // a normal one is only its 4 bytes, and free again it is what Android's initializer makes
    uint32_t m = 0;
    GET(trylock_, int (*)(uint32_t *), "pthread_mutex_trylock");
    CHECK(trylock_(&m) == 0 && trylock_(&m) == B_EBUSY && p_unlock(&m) == 0 && m == 0);
}

// ---- network: a little echo server behind the made-up addresses ------------------------------------------
static bool echo_accepts(const char *host, int port, void *u) { (void)u; return !strcmp(host, "echo.test") && port == 80; }
static void echo_serve(VConn *c, void *u) {
    (void)u;
    char buf[256];
    int n;
    while ((n = vconn_read(c, buf, sizeof buf, 5000)) > 0) vconn_write(c, buf, (size_t)n);
    vconn_close(c);
}
static void test_net(void) {
    VnetHandler h = { echo_accepts, echo_serve, NULL };
    vnet_set_handler(&h);
    GET(gai_, int (*)(const char *, const char *, const void *, void **), "getaddrinfo");
    GET(freeai_, void (*)(void *), "freeaddrinfo");
    GET(socket_, int (*)(int, int, int), "socket");
    GET(connect_, int (*)(int, const void *, unsigned), "connect");
    GET(send_, int (*)(int, const void *, size_t, int), "send");
    GET(recv_, int (*)(int, void *, size_t, int), "recv");
    GET(poll_, int (*)(void *, unsigned, int), "poll");
    GET(close_, int (*)(int), "close");
    GET(errno_, int *(*)(void), "__errno");
    GET(fcntl_, int (*)(int, int, int), "fcntl");
    void *ai = NULL;
    CHECK(gai_("echo.test", "http", NULL, &ai) == 0 && ai);
    const void *sa = *(void **)((char *)ai + 24);    // ai_addr
    int fd = socket_(2, 1, 0);
    CHECK(fd >= BIONIC_SOCK_FD_BASE);
    CHECK(connect_(fd, sa, 16) == 0);
    fcntl_(fd, 4, 0x800);                             // non-blocking
    char buf[64];
    CHECK(recv_(fd, buf, sizeof buf, 0) == -1 && *errno_() == B_EAGAIN);
    CHECK(send_(fd, "ping", 4, 0x4000) == 4);
    struct { int fd; short ev, rev; } pfd = { fd, 1, 0 };
    CHECK(poll_(&pfd, 1, 2000) == 1 && (pfd.rev & 1));
    CHECK(recv_(fd, buf, sizeof buf, 0) == 4 && !memcmp(buf, "ping", 4));
    close_(fd);
    freeai_(ai);
    // somewhere nobody answers: connection refused, like being offline
    CHECK(gai_("ads.example.com", "443", NULL, &ai) == 0);
    fd = socket_(2, 1, 0);
    CHECK(connect_(fd, *(void **)((char *)ai + 24), 16) == -1 && *errno_() == B_ECONNREFUSED);
    close_(fd);
    freeai_(ai);
    // pipes
    GET(pipe_, int (*)(int *), "pipe");
    GET(read_, int (*)(int, void *, size_t), "read");
    GET(write_, int (*)(int, const void *, size_t), "write");
    int p[2];
    CHECK(pipe_(p) == 0);
    CHECK(write_(p[1], "x", 1) == 1 && read_(p[0], buf, 1) == 1 && buf[0] == 'x');
    close_(p[1]);
    CHECK(read_(p[0], buf, 1) == 0);                  // writer closed: end of file
    close_(p[0]);
}

static void test_formats(void) {
    GET(snprintf_, int (*)(char *, size_t, const char *, ...), "snprintf");
    GET(sscanf_, int (*)(const char *, const char *, ...), "sscanf");
    char b[128];
    snprintf_(b, sizeof b, "%zu|%5zd|%jd|%ju|%td|%hhx|%lld|%%z", (size_t)42, (ssize_t)-7, (intmax_t)-5000000000LL,
              (uintmax_t)6000000000ULL, (ptrdiff_t)-3, 0x1ab, 1234567890123LL);
    CHECK(!strcmp(b, "42|   -7|-5000000000|6000000000|-3|ab|1234567890123|%z") || !strcmp(b, "42|   -7|-5000000000|6000000000|-3|1ab|1234567890123|%z"));
    unsigned char rgb[4] = {9, 9, 9, 0x77};
    CHECK(sscanf_("ff8001", "%2hhx%2hhx%2hhx", &rgb[0], &rgb[1], &rgb[2]) == 3);
    CHECK(rgb[0] == 0xff && rgb[1] == 0x80 && rgb[2] == 0x01 && rgb[3] == 0x77);   // nothing past the 3 bytes
    size_t z = 0; intmax_t j = 0; char word[16];
    CHECK(sscanf_("17 -9000000000 [abc]", "%zu %jd [%15[^]]]", &z, &j, word) == 3 && z == 17 && j == -9000000000LL && !strcmp(word, "abc"));
}

static void test_regex(void) {
    GET(regcomp_, int (*)(void *, const char *, int), "regcomp");
    GET(regexec_, int (*)(const void *, const char *, size_t, void *, int), "regexec");
    GET(regfree_, void (*)(void *), "regfree");
    struct { int32_t magic, nsub; void *endp, *g; } re;     // Android's 32-bit regex_t
    struct { int32_t so, eo; } m[3];
    CHECK(sizeof re == 16 && sizeof m[0] == 8);
    // what the game does with every content package name: the name without "-r<revision>..."
    CHECK(regcomp_(&re, "(.*)-r[0-9]+", 3) == 0 && re.nsub == 1);
    const char *name = "DLCIndex-v4_69_UNTROUBLEDVASES_PATCH2-r497432-LYOXW1QI";
    CHECK(regexec_(&re, name, 2, m, 0) == 0);
    CHECK(m[0].so == 0 && m[0].eo == 45 && m[1].so == 0 && m[1].eo == 37);
    CHECK(regexec_(&re, "DLCIndex", 2, m, 0) == 1);
    CHECK(regexec_(&re, "a-R12", 2, m, 0) == 0 && m[1].eo == 1);           // REG_ICASE
    regfree_(&re);
    CHECK(regcomp_(&re, "^(ab|cd)+x{2,3}$", 1) == 0);
    CHECK(regexec_(&re, "abcdabxxx", 3, m, 0) == 0 && m[1].so == 4 && m[1].eo == 6);
    CHECK(regexec_(&re, "abxxxx", 0, NULL, 0) == 1 && regexec_(&re, "abX", 0, NULL, 0) == 1);
    regfree_(&re);
    CHECK(regcomp_(&re, "[[:digit:]]+\\.[^.]*$", 1) == 0);
    CHECK(regexec_(&re, "file 12.png", 1, m, 0) == 0 && m[0].so == 5 && m[0].eo == 11);
    regfree_(&re);
    CHECK(regcomp_(&re, "\\(a*\\)b", 0) == 0 && re.nsub == 1);              // basic syntax
    CHECK(regexec_(&re, "xaab", 2, m, 0) == 0 && m[1].so == 1 && m[1].eo == 3);
    regfree_(&re);
    CHECK(regcomp_(&re, "(a", 1) != 0 && regcomp_(&re, "*a", 1) != 0 && regcomp_(&re, "[a", 1) != 0);
    CHECK(regcomp_(&re, "(a*)*b", 1) == 0);                                  // must not hang
    CHECK(regexec_(&re, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaac", 0, NULL, 0) == 1);
    regfree_(&re);

    // BSD word boundaries: the five patterns the game compiles for package names (0.1.4 log: error 4)
    static const char *const game_patterns[] = {
        "\\.([0-9]+\\.[0-9]+\\.[0-9]+)[[:>:]]",
        "\\.(na|row|azn|azn_row)[[:>:]]",
        "\\.(amazon|nokia)[[:>:]]",
        "\\.(ios|android)[[:>:]]",
        "\\.(fr|it|de|es|zh-Hans|zh-Hant|kr|pt|ru|da|sv|no|nl|tr|th|en)[[:>:]]",
    };
    for (int flags = 1; flags <= 3; flags += 2) {              // REG_EXTENDED, with and without REG_ICASE
        for (size_t i = 0; i < sizeof game_patterns / sizeof game_patterns[0]; i++) {
            CHECK(regcomp_(&re, game_patterns[i], flags) == 0 && re.nsub == 1);
            regfree_(&re);
        }
    }
    CHECK(regcomp_(&re, game_patterns[0], 3) == 0);
    CHECK(regexec_(&re, "core.4.69.5.zip", 2, m, 0) == 0 && m[0].so == 4 && m[0].eo == 11 && m[1].so == 5 && m[1].eo == 11);
    CHECK(regexec_(&re, "core.4.69.5", 2, m, 0) == 0 && m[1].eo == 11);           // the end of the text ends a word
    CHECK(regexec_(&re, "core.4.69.5x", 2, m, 0) == 1);                           // 5x: the word goes on
    regfree_(&re);
    CHECK(regcomp_(&re, game_patterns[1], 3) == 0);
    CHECK(regexec_(&re, "textpools.row.zip", 2, m, 0) == 0 && m[1].so == 10 && m[1].eo == 13);
    CHECK(regexec_(&re, "textpools.rowx.zip", 2, m, 0) == 1);
    CHECK(regexec_(&re, "a.azn_row-r1", 2, m, 0) == 0 && m[1].so == 2 && m[1].eo == 9);   // not "azn": "_" is a word character
    CHECK(regexec_(&re, "a.NA-r5", 2, m, 0) == 0 && m[1].eo == 4);                   // REG_ICASE
    regfree_(&re);
    CHECK(regcomp_(&re, game_patterns[4], 3) == 0);
    CHECK(regexec_(&re, "textpools.zh-Hant.zip", 2, m, 0) == 0 && m[1].so == 10 && m[1].eo == 17);
    CHECK(regexec_(&re, "x.english", 2, m, 0) == 1);
    regfree_(&re);
    CHECK(regcomp_(&re, "[[:<:]]ab", 1) == 0);                 // a word starts
    CHECK(regexec_(&re, "xab ab", 1, m, 0) == 0 && m[0].so == 4);
    CHECK(regexec_(&re, "ab", 1, m, 0) == 0 && m[0].so == 0);
    CHECK(regexec_(&re, "ab", 1, m, 1) == 1);                  // REG_NOTBOL: the start is not a line start
    CHECK(regexec_(&re, "_ab", 1, m, 0) == 1);
    regfree_(&re);
    CHECK(regcomp_(&re, "b[[:>:]]", 1) == 0);
    CHECK(regexec_(&re, "ab", 1, m, 2) == 1);                  // REG_NOTEOL: the end is not a line end
    CHECK(regexec_(&re, "ab.", 1, m, 2) == 0);
    regfree_(&re);
    CHECK(regcomp_(&re, "a[[:foo:]]", 1) == 4);                // still an unknown class: REG_ECTYPE
    CHECK(regcomp_(&re, "[[:<:]]a", 1) == 0);                  // a try that fails at its boundary must not end the search
    CHECK(regexec_(&re, "xa a", 1, m, 0) == 0 && m[0].so == 3);
    regfree_(&re);
    CHECK(regcomp_(&re, "^b", 9) == 0);                        // REG_NEWLINE: "^" after a newline, further on
    CHECK(regexec_(&re, "a\nb", 1, m, 0) == 0 && m[0].so == 2);
    regfree_(&re);
}

static void test_misc(void) {
    GET(fnmatch_, int (*)(const char *, const char *, int), "fnmatch");
    CHECK(fnmatch_("*.png", "a/b/c.png", 0) == 0);
    CHECK(fnmatch_("file[0-9].txt", "file7.txt", 0) == 0);
    CHECK(fnmatch_("file[!0-9].txt", "file7.txt", 0) != 0);
    CHECK(fnmatch_("?x*", "ax", 0) == 0 && fnmatch_("?x*", "x", 0) != 0);
    GET(ctype_, const char **, "_ctype_");
    CHECK(((*ctype_ + 1)['7'] & 0x04) && ((*ctype_ + 1)['a'] & 0x02) && !((*ctype_ + 1)['!'] & 0x07));
    GET(aeabi_memset_, void (*)(void *, size_t, int), "__aeabi_memset");
    char b[8] = {0};
    aeabi_memset_(b, 3, 'z');
    CHECK(!strcmp(b, "zzz"));
}

// ---- the game's memory (heap.c) ---------------------------------------------------------------------------------------
typedef struct { void *(*malloc)(size_t), *(*calloc)(size_t, size_t), *(*realloc)(void *, size_t); void (*free)(void *); } Heap;
static Heap g_heap;
static void *volatile g_passed[64];              // blocks that one thread takes and another gives back
static unsigned g_heap_bad;
static void *heap_work(void *u) {
    unsigned seed = (unsigned)(uintptr_t)u;
    enum { HELD = 200 };
    uint8_t *held[HELD] = {0};
    unsigned size[HELD] = {0}, bad = 0;
    for (int i = 0; i < 60000; i++) {
        unsigned k = rand_r(&seed) % HELD, n = rand_r(&seed) % 3 ? rand_r(&seed) % 100 : rand_r(&seed) % 700, how = rand_r(&seed) % 4;
        uint8_t mark = (uint8_t)(k * 7 + (uintptr_t)u);
        for (unsigned j = 0; j < size[k]; j++) bad += held[k][j] != mark;
        if (how == 0 && held[k]) {               // grown or made smaller: what was in it stays
            held[k] = g_heap.realloc(held[k], n ? n : 1);
            for (unsigned j = 0; j < size[k] && j < n; j++) bad += held[k][j] != mark;
        } else {
            g_heap.free(held[k]);
            held[k] = how == 1 ? g_heap.calloc(1, n) : g_heap.malloc(n);
            if (how == 1) for (unsigned j = 0; j < n; j++) bad += held[k][j] != 0;
        }
        if (!held[k] || ((uintptr_t)held[k] & 7)) { bad++; size[k] = 0; continue; }
        size[k] = n;
        memset(held[k], mark, n);
        if (i % 50 == 0) g_heap.free(__atomic_exchange_n(&g_passed[rand_r(&seed) % 64], g_heap.malloc(1 + n % 256), __ATOMIC_ACQ_REL));
    }
    for (int k = 0; k < HELD; k++) g_heap.free(held[k]);
    __atomic_add_fetch(&g_heap_bad, bad, __ATOMIC_RELAXED);
    return NULL;
}
static void test_heap(void) {
    g_heap = (Heap){ (void *(*)(size_t))sym_lookup("malloc"), (void *(*)(size_t, size_t))sym_lookup("calloc"), (void *(*)(void *, size_t))sym_lookup("realloc"),
                     (void (*)(void *))sym_lookup("free") };
    pthread_t t[4];
    for (int i = 0; i < 4; i++) pthread_create(&t[i], NULL, heap_work, (void *)(uintptr_t)(i + 1));
    for (int i = 0; i < 4; i++) pthread_join(t[i], NULL);
    CHECK(g_heap_bad == 0);
    char *a = g_heap.malloc(24), *b;
    CHECK(bionic_block_size(a) == 24);
    g_heap.free(a);
    b = g_heap.malloc(20);
    CHECK((void *)a == (void *)b);               // the same size: the same place, still warm
    g_heap.free(b);
    b = strdup("from the C library");            // what the C library made can be given back in the same way
    CHECK((b = g_heap.realloc(b, 300)) && !strcmp(b, "from the C library"));
    g_heap.free(b);
    g_heap.free(NULL);
    CHECK(g_heap.calloc(0x10000, 0x10000) == NULL);
    int (*cmp)(const char *, const char *, size_t) = (int (*)(const char *, const char *, size_t))sym_lookup("strncmp");
    CHECK(cmp("<!--", "<!", 2) == 0 && cmp("ab", "abc", 5) < 0 && cmp("b", "abc", 1) > 0 && cmp("x", "y", 0) == 0 && cmp("\xe9", "a", 1) > 0);
}

int main(void) {
    char logpath[256];
    mkdir(plat_data_dir(), 0777);
    snprintf(logpath, sizeof logpath, "%s/test_log.txt", plat_data_dir());
    log_init(logpath);
    bionic_init();
    bionic_register_all();
    test_paths();
    test_files();
    test_time();
    test_sleep();
    test_math();
    test_setjmp();
    test_threads();
    test_thread_ends();
    test_reading();
    test_own_files();
    test_packages_together();
    test_locks_under_load();
    test_net();
    test_misc();
    test_formats();
    test_regex();
    test_heap();
    log_close();
    printf("bionic tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
