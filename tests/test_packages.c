// The content packages (src/content) on the PC bench, with small ones made up here: unpacking them, the next start
// from packages.bin, repairing a damaged one, saying which are missing, answering the game's file calls from memory,
// and not handing packages out faster than the game unpacks them. Also what log.c keeps of the run before.
#include "../src/content/index.h"
#include "../src/content/pack.h"
#include "../src/content/packages.h"
#include "../src/content/moves.h"
#include "../src/content/ready.h"
#include "../src/android/bionic.h"
#include "../src/core/log.h"
#include "../src/platform/platform.h"
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <zlib.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// ---- files -------------------------------------------------------------------------------------------------
static const char *at(const char *fmt, ...) {               // a path in the data folder (4 at a time)
    static char p[4][512];
    static int k;
    char *o = p[k = (k + 1) % 4];
    int n = snprintf(o, sizeof p[0], "%s/", plat_data_dir());
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(o + n, sizeof p[0] - (size_t)n, fmt, ap);
    va_end(ap);
    return o;
}

static void put(const char *path, const void *d, size_t n) {
    char p[512];
    snprintf(p, sizeof p, "%s", path);
    for (char *s = p + strlen(plat_data_dir()) + 1; *s; s++) if (*s == '/') { *s = 0; mkdir(p, 0777); *s = '/'; }
    FILE *f = fopen(p, "wb");
    if (!f) { perror(p); exit(1); }
    fwrite(d, 1, n, f);
    fclose(f);
}

static size_t get(const char *path, void *out, size_t n) {   // bytes read; 0: not there
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    size_t k = fread(out, 1, n, f);
    fclose(f);
    return k;
}

static bool there(const char *path) { struct stat st; return stat(path, &st) == 0; }

// ---- a zip with stored entries ----------------------------------------------------------------------------------
typedef struct { const char *name; const void *d; size_t n; } Part;

static void w16(uint8_t **p, unsigned v) { *(*p)++ = (uint8_t)v; *(*p)++ = (uint8_t)(v >> 8); }
static void w32(uint8_t **p, uint32_t v) { w16(p, v & 0xffff); w16(p, v >> 16); }

static size_t make_zip(uint8_t *out, const Part *parts, int count) {
    uint8_t *p = out, dir[1024], *d = dir;
    for (int i = 0; i < count; i++) {
        size_t len = strlen(parts[i].name);
        uint32_t crc = (uint32_t)crc32(0, parts[i].d, (uInt)parts[i].n), offset = (uint32_t)(p - out);
        w32(&p, 0x04034b50); w16(&p, 20); w16(&p, 0); w16(&p, 0); w32(&p, 0); w32(&p, crc);
        w32(&p, (uint32_t)parts[i].n); w32(&p, (uint32_t)parts[i].n); w16(&p, (unsigned)len); w16(&p, 0);
        memcpy(p, parts[i].name, len); p += len;
        memcpy(p, parts[i].d, parts[i].n); p += parts[i].n;
        w32(&d, 0x02014b50); w16(&d, 20); w16(&d, 20); w16(&d, 0); w16(&d, 0); w32(&d, 0); w32(&d, crc);
        w32(&d, (uint32_t)parts[i].n); w32(&d, (uint32_t)parts[i].n); w16(&d, (unsigned)len); w16(&d, 0); w16(&d, 0);
        w16(&d, 0); w16(&d, 0); w32(&d, 0); w32(&d, offset);
        memcpy(d, parts[i].name, len); d += len;
    }
    uint32_t start = (uint32_t)(p - out), size = (uint32_t)(d - dir);
    memcpy(p, dir, size); p += size;
    w32(&p, 0x06054b50); w16(&p, 0); w16(&p, 0); w16(&p, (unsigned)count); w16(&p, (unsigned)count);
    w32(&p, size); w32(&p, start); w16(&p, 0);
    return (size_t)(p - out);
}

// ---- the card: an index, and packages --------------------------------------------------------------------------------
static const struct { const char *rel, *platform, *tier, *language; bool unzip, ours; } K[] = {
    { "4_2_Beta/Menu-iphone-r2-BB",   "all",     "iphone", "all", false, true },
    { "4_1_Alpha/Game-25-r1-AA",      "all",     "25",     "all", false, true },
    { "4_1_Alpha/Game-100-r1-AA",     "all",     "100",    "all", false, false },   // another device's size
    { "4_1_Alpha/Sound-wav-r1-AC",    "android", "wav",    "en",  false, true },
    { "4_1_Alpha/Text-es-r1-AD",      "all",     "all",    "es",  false, false },   // another language
    { "4_1_Alpha/Menu-iphone-r1-AE",  "ios",     "iphone", "all", false, false },   // another system
    { "4_2_Beta/movie-r3-BC",         "all",     "iphone", "en",  true,  true },    // a video: also unpacked beside
};
enum { KINDS = sizeof K / sizeof K[0], OURS = 4 };

static uint8_t g_buf[8 << 20];

enum { LIST = 12000 };
static void list_of(int i, char *out, size_t n) {            // one of them long enough to be worth packing
    size_t k = (size_t)snprintf(out, n, "BGrm list of %s", K[i].rel);
    for (int f = 0; i == 1 && f < 200; f++) k += (size_t)snprintf(out + k, n - k, "\nSome_Building_%d_Image_%d.rgb %d", f * 37 % 100, f, f * 1000);
}

static void put_package(int i) {
    static uint8_t inner[300000], outer[300000], content[200000];
    static char list[LIST];
    list_of(i, list, sizeof list);
    for (size_t k = 0; k < sizeof content; k++) content[k] = (uint8_t)(k * 7 + (size_t)i);
    Part in[] = { { K[i].unzip ? "movie.mp4" : "a.bin", content, 100000 + (size_t)i * 1000 } };
    size_t n1 = make_zip(inner, in, 1);
    Part out[] = { { "0", list, strlen(list) }, { "1", inner, n1 } };
    put(at("dlc/%s.zip", K[i].rel), outer, make_zip(outer, out, 2));
}

static void put_index(const char *name, int twice) {
    static char xml[20000];
    size_t n = (size_t)snprintf(xml, sizeof xml, "<?xml version=\"1.0\"?>\n<DlcIndex>\n");
    for (int k = 0; k < KINDS + twice; k++) {
        int i = k < KINDS ? k : 1;               // the first start's packages are in the real one twice
        static char list[LIST];
        char file[200];
        list_of(i, list, sizeof list);
        snprintf(file, sizeof file, "%s.zip", K[i].rel);
        *strchr(file, '/') = ':';
        n += (size_t)snprintf(xml + n, sizeof xml - n,
            "<Package platform=\"%s\" unzip=\"%s\" minVersion=\"4.69.0\" tier=\"%s\">\n<LocalDir name=\"dlc\"/>\n<FileSize val=\"100\"/>\n"
            "<UncompressedFileSize val=\"110\"/>\n<IndexFileCRC val=\"%lu\"/>\n<FileName val=\"%s\"/>\n<Language val=\"%s\"/>\n</Package>\n",
            K[i].platform, K[i].unzip ? "true" : "false", K[i].tier, crc32(0, (const Bytef *)list, (uInt)strlen(list)), file, K[i].language);
    }
    n += (size_t)snprintf(xml + n, sizeof xml - n, "</DlcIndex>\n");
    Part p = { "DLCIndex.xml", xml, n };
    put(at("dlc/%s", name), g_buf, make_zip(g_buf, &p, 1));
}

// ---- the tests ---------------------------------------------------------------------------------------------------------
static bool stop_at_once(const char *what, float f, void *u) { (void)u; return !strstr(what, "Unpacking") || f <= 0; }

static PackagesResult prepare(PackagesProgress cb) { PackagesResult r; packages_prepare(cb, NULL, &r); return r; }

static bool whole(int i) {                       // both files as they were made?
    static char list[LIST];
    list_of(i, list, sizeof list);
    size_t n = get(at("app/files/dlc/%s/0", K[i].rel), g_buf, sizeof g_buf);
    bool ok = n == strlen(list) && !memcmp(g_buf, list, n);
    n = get(at("app/files/dlc/%s/1", K[i].rel), g_buf, sizeof g_buf);
    return ok && n > 100000 && !memcmp(g_buf + n - 22, "PK\5\6", 4);
}

// What is kept on the card between two starts is packed (pack.c)
static void test_pack(void) {
    static uint8_t plain[70000], packed[70000], back[70000];
    unsigned seed = 1;
    for (size_t i = 0; i < sizeof plain; i++) plain[i] = (uint8_t)("a list of names "[i % 16] + (i / 160) % 3);
    size_t n = pack(packed, sizeof packed, plain, sizeof plain);
    CHECK(n && n < sizeof plain / 4 && pack_open(back, sizeof back, packed, n) && !memcmp(back, plain, sizeof plain));
    CHECK(!pack_open(back, sizeof back - 1, packed, n) && !pack_open(back, sizeof back, packed, n / 2));    // not what is said of it
    CHECK(!pack(packed, n - 1, plain, sizeof plain));                        // no room for it
    packed[n / 2] ^= 0x55;
    memset(back, 0, sizeof back);
    CHECK(!pack_open(back, sizeof back, packed, n) || memcmp(back, plain, sizeof plain));    // (a wrong one may still have the right length: the files have a checksum)
    for (size_t i = 0; i < sizeof plain; i++) plain[i] = (uint8_t)rand_r(&seed);
    CHECK(!pack(packed, sizeof packed, plain, sizeof plain) && !pack(packed, sizeof packed, plain, 3));          // not worth it
}

static void test_index(void) {
    static char xml[4096];
    char pick[160];
    CHECK(index_pick("<M><IndexFile index=\"dlc:DLCIndex-v4_70_X-r1.zip\"/>\n<IndexFile index=\"dlc:DLCIndex-v4_69_P2-r9-A.zip\" version=\"4.69.0\"/>"
                     "<IndexFile index=\"dlc:DLCIndex-v4_69_P1-r8-A.zip\"/></M>", pick, sizeof pick) && !strcmp(pick, "dlc/DLCIndex-v4_69_P2-r9-A.zip"));
    CHECK(!index_pick("<M><IndexFile index=\"dlc:DLCIndex-v4_12_X-r1.zip\"/></M>", pick, sizeof pick));
    // Nothing outside the dlc folder, whatever the index says
    snprintf(xml, sizeof xml, "<Package platform=\"all\" tier=\"all\"><FileName val=\"..:evil.zip\"/><Language val=\"all\"/></Package>"
             "<Package platform=\"all\" tier=\"all\"><FileName val=\"A:B/../../c.zip\"/><Language val=\"all\"/></Package>");
    IndexPackage *l;
    CHECK(index_packages(xml, &l) == 0);
    free(l);
}

static void test_unpacking(void) {
    PackagesResult r = prepare(NULL);            // nothing on the card yet
    CHECK(r.total == 0 && r.ready == 0);
    put_index("DLCIndex-v4_69_T-r1-X.zip", 1);
    static const char master[] = "<M><IndexFile index=\"dlc:DLCIndex-v4_69_T-r1-X.zip\" version=\"4.69.0\"/></M>";
    Part p = { "DLCIndex.xml", master, sizeof master - 1 };
    put(at("dlc/DLCIndex.zip"), g_buf, make_zip(g_buf, &p, 1));
    for (int i = 0; i < KINDS; i++) put_package(i);

    r = prepare(stop_at_once);                   // the user stops it: nothing half done stays behind as if whole
    CHECK(r.stopped && r.ready < OURS && !r.missing);
    r = prepare(NULL);
    CHECK(r.total == OURS && r.ready == OURS && !r.missing && !r.repaired && r.unpacked > 0);
    for (int i = 0; i < KINDS; i++) CHECK(K[i].ours == there(at("app/files/dlc/%s", K[i].rel)) && (!K[i].ours || whole(i)));
    CHECK(get(at("app/files/dlc/movie.mp4"), g_buf, sizeof g_buf) == 106000);
    CHECK(there(at("app/packages.bin")) && !there(at("missing-content.txt")));

    r = prepare(NULL);                           // the next start: from packages.bin
    CHECK(r.total == OURS && r.ready == OURS && r.unpacked == 0);
}

// packages.bin as 0.2.9 and older ones wrote it, with the lists as they are: read, and written anew
static void test_old_store(void) {
    typedef struct { char magic[8], index[160]; uint32_t index_size, count, data_size, crc; } Head;
    typedef struct { char rel[136]; uint32_t size0, size1, at, ready; } Old;
    typedef struct { Old o; uint32_t packed; } New;
    static char list[LIST];
    size_t n = get(at("app/packages.bin"), g_buf, sizeof g_buf);
    Head h;
    memcpy(&h, g_buf, sizeof h);
    CHECK(n > sizeof h && !memcmp(h.magic, "TSTOPKG2", 8) && h.count == OURS);
    static uint8_t old[1 << 20];
    uint8_t *records = old + sizeof h, *data = records + h.count * sizeof(Old), *to = data;
    bool packed = false;
    for (uint32_t i = 0; i < h.count; i++) {
        New r;
        memcpy(&r, g_buf + sizeof h + i * sizeof r, sizeof r);
        packed |= r.packed && r.packed < r.o.size0;
        for (int k = 0; k < KINDS; k++) if (!strcmp(K[k].rel, r.o.rel)) list_of(k, list, sizeof list);
        CHECK(strlen(list) == r.o.size0);
        r.o.at = (uint32_t)(to - data);
        memcpy(to, list, r.o.size0);
        to += r.o.size0;
        memcpy(records + i * sizeof(Old), &r.o, sizeof r.o);
    }
    CHECK(packed);
    memcpy(h.magic, "TSTOPKG1", 8);
    h.data_size = (uint32_t)(to - data);
    h.crc = (uint32_t)crc32(crc32(0, records, h.count * sizeof(Old)), data, h.data_size);
    memcpy(old, &h, sizeof h);
    put(at("app/packages.bin"), old, (size_t)(to - old));
    PackagesResult r = prepare(NULL);
    CHECK(r.total == OURS && r.ready == OURS && r.unpacked == 0);
    static uint8_t again[1 << 20];
    CHECK(get(at("app/packages.bin"), again, sizeof again) == n && !memcmp(again, g_buf, n));        // the same as before it was made old
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 0);
}

static void test_damage(void) {
    // A crash while the game unpacked it: "0" whole, "1" cut short
    size_t n = get(at("app/files/dlc/%s/1", K[1].rel), g_buf, sizeof g_buf);
    put(at("app/files/dlc/%s/1", K[1].rel), g_buf, n / 2);
    remove(at("app/packages.bin"));
    PackagesResult r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 1 && r.repaired == 1 && whole(1));

    // packages.bin damaged: not believed
    n = get(at("app/packages.bin"), g_buf, sizeof g_buf);
    g_buf[n - 5] ^= 1;
    put(at("app/packages.bin"), g_buf, n);
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 0);
    // cut short
    n = get(at("app/packages.bin"), g_buf, sizeof g_buf);
    put(at("app/packages.bin"), g_buf, n / 2);
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 0);

    // The user deleted the unpacked folders, packages.bin stayed
    for (int i = 0; i < KINDS; i++) { remove(at("app/files/dlc/%s/0", K[i].rel)); remove(at("app/files/dlc/%s/1", K[i].rel)); }
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == OURS && whole(0) && whole(3));

    // One zip not on the card, one damaged: said, and put on the list; once they are there only they are unpacked
    remove(at("app/packages.bin"));
    remove(at("app/files/dlc/%s/0", K[0].rel));
    remove(at("app/files/dlc/%s/0", K[3].rel));
    remove(at("dlc/%s.zip", K[0].rel));
    put(at("dlc/%s.zip", K[3].rel), "not a zip", 9);
    r = prepare(NULL);
    CHECK(r.total == OURS && r.ready == OURS - 2 && r.missing == 2);
    n = get(at("missing-content.txt"), g_buf, sizeof g_buf - 1);
    g_buf[n] = 0;
    CHECK(strstr((char *)g_buf, "4_2_Beta/Menu-iphone-r2-BB.zip\n") && strstr((char *)g_buf, "4_1_Alpha/Sound-wav-r1-AC.zip\n"));
    r = prepare(NULL);
    CHECK(r.ready == OURS - 2 && r.missing == 2);
    put_package(0);
    put_package(3);
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 2 && !r.missing && whole(0) && whole(3));
    CHECK(!there(at("missing-content.txt")));
}

// The game's own file calls: answered from memory, and right
static void test_game_calls(void) {
    PackagesResult r = prepare(NULL);
    CHECK(r.ready == OURS);
#define GAME(type, name) ((__typeof__(type))sym_lookup(name))
    int (*stat_)(const char *, void *) = GAME(stat_, "stat");
    int (*unlink_)(const char *) = GAME(unlink_, "unlink");
    void *(*opendir_)(const char *) = GAME(opendir_, "opendir");
    void *(*readdir_)(void *) = GAME(readdir_, "readdir");
    int (*closedir_)(void *) = GAME(closedir_, "closedir");
    FILE *(*fopen_)(const char *, const char *) = GAME(fopen_, "fopen");
    size_t (*fread_)(void *, size_t, size_t, FILE *) = GAME(fread_, "fread");
    int (*fclose_)(FILE *) = GAME(fclose_, "fclose");
    CHECK(stat_ && unlink_ && opendir_ && readdir_ && closedir_ && fopen_ && fread_ && fclose_);
    if (g_fail) return;
#define DLC BIONIC_FILES_DIR "/dlc"
    unsigned char st[104];
    static unsigned char buf[LIST];
    int64_t size;
    uint32_t mode;
    static char list[LIST];
    list_of(1, list, sizeof list);
    CHECK(strlen(list) > 5000);

    // Taken away behind its back: the answers still come (they are not from the card)
    CHECK(rename(at("app/files/dlc/4_1_Alpha"), at("app/files/dlc/away")) == 0);
    CHECK(stat_(DLC "/4_1_Alpha/Game-25-r1-AA/0", st) == 0);
    memcpy(&size, st + 48, 8);
    memcpy(&mode, st + 16, 4);
    CHECK(size == (int64_t)strlen(list) && (mode & 0170000) == 0100000);
    CHECK(stat_(DLC "/4_1_Alpha/Game-25-r1-AA", st) == 0);
    memcpy(&mode, st + 16, 4);
    CHECK((mode & 0170000) == 0040000);
    CHECK(stat_(DLC "/4_1_Alpha", st) == 0);
    CHECK(stat_(DLC "/4_1_Alpha/Game-100-r1-AA", st) == -1);
    CHECK(stat_(DLC "/4_1_Alph", st) == -1 && stat_(DLC "/4_1_Alpha/Game-25-r1-A", st) == -1 && stat_(DLC "/4_1_Alpha/Game-25-r1-AA/2", st) == -1);
    FILE *f = fopen_(DLC "/4_1_Alpha/Game-25-r1-AA/0", "rb");
    CHECK(f && fread_(buf, 1, sizeof buf, f) == strlen(list) && !memcmp(buf, list, strlen(list)));
    if (f) fclose_(f);
    CHECK(rename(at("app/files/dlc/away"), at("app/files/dlc/4_1_Alpha")) == 0);

    // The groups, and the packages of one
    char names[400] = "";
    for (int pass = 0; pass < 2; pass++) {
        void *d = opendir_(pass ? DLC "/4_1_Alpha" : DLC), *e;
        CHECK(d != NULL);
        while (d && (e = readdir_(d))) {
            CHECK(((uint8_t *)e)[18] == 4);      // d_type: a folder
            strcat(strcat(names, (char *)e + 19), "|");
        }
        if (d) closedir_(d);
    }
    CHECK(!strcmp(names, "4_1_Alpha|4_2_Beta|Game-25-r1-AA|Sound-wav-r1-AC|"));

    // The lists are let go once the town is asked for: then from the card
    packages_release();
    f = fopen_(DLC "/4_1_Alpha/Game-25-r1-AA/0", "rb");
    CHECK(f && fread_(buf, 1, sizeof buf, f) == strlen(list) && !memcmp(buf, list, strlen(list)));
    if (f) fclose_(f);

    // The game deletes a package itself: no longer answered from memory, and all is checked at the next start
    // A package's folder with its files still in it can't be removed (the game tries, in every language but English): nothing has changed
    int (*rmdir_)(const char *) = GAME(rmdir_, "rmdir"), (*remove_)(const char *) = GAME(remove_, "remove");
    CHECK(rmdir_(DLC "/4_1_Alpha/Game-25-r1-AA") == -1 && remove_(DLC "/4_1_Alpha/Game-25-r1-AA") == -1);
    CHECK(there(at("app/packages.bin")) && stat_(DLC "/4_1_Alpha/Game-25-r1-AA/0", st) == 0);
    CHECK(unlink_(DLC "/4_1_Alpha/Game-25-r1-AA/0") == 0 && stat_(DLC "/4_1_Alpha/Game-25-r1-AA/0", st) == -1);
    CHECK(!there(at("app/packages.bin")));
    r = prepare(NULL);
    CHECK(r.ready == OURS && r.unpacked == 1);
}

// 16 packages at once; the next waits until the game has begun to unpack one ("0" is written first), but not long
static volatile int g_handed;
static void *deliver(void *u) {
    (void)u;
    for (int i = 0; i < 19; i++) { packages_before_delivery(); g_handed++; }
    return NULL;
}

static void test_throttle(void) {
    pthread_t t;
    pthread_create(&t, NULL, deliver, NULL);
    plat_sleep_ms(300);
    CHECK(g_handed == 16);
    bionic_file_changed(at("app/files/dlc/4_9_New/Thing-25-r9-ZZ/0"));
    plat_sleep_ms(300);
    CHECK(g_handed == 17);
    bionic_file_changed(at("app/files/dlc/4_9_New/Thing-25-r9-ZZ/1"));    // its "1" says nothing new
    plat_sleep_ms(300);
    CHECK(g_handed == 17);
    bionic_file_changed(at("app/files/dlc/4_9_New/Other-25-r9-ZZ/0"));
    plat_sleep_ms(300);
    CHECK(g_handed == 18);
    uint64_t t0 = plat_ms();
    pthread_join(t, NULL);                       // nothing more is unpacked: handed over all the same
    CHECK(g_handed == 19 && plat_ms() - t0 < 6000);
}

// The logs of the runs before are kept, ten in all
static void test_log(void) {
    char log[512], name[32], text[64];
    snprintf(log, sizeof log, "%s", at("log.txt"));
    snprintf(text, sizeof text, "%s", at("log-previous.txt"));                 // as 0.4.9 left it behind
    FILE *f = fopen(text, "w");
    if (f) { fputs("an old crash, in a file of its own\n", f); fclose(f); }
    f = fopen(log, "w");
    if (f) { fputs("the last run of an older version\n", f); fclose(f); }
    log_init(log);
    CHECK(!there(at("log-previous.txt")) && get(at("log-3.txt"), g_buf, 200) > 10 && strstr((char *)g_buf, "an old crash"));
    CHECK(get(at("log-2.txt"), g_buf, 200) > 10 && strstr((char *)g_buf, "older version"));
    log_close();
    for (int i = 1; i <= 12; i++) {
        log_init(log);
        LOGI("test", "run number %d.", i);
        log_close();
    }
    memset(g_buf, 0, 200);
    CHECK(get(at("log-2.txt"), g_buf, 200) > 10 && strstr((char *)g_buf, "number 11."));
    memset(g_buf, 0, 200);
    snprintf(name, sizeof name, "log-10.txt");
    CHECK(get(at(name), g_buf, 200) > 10 && strstr((char *)g_buf, "number 3.") && !there(at("log-11.txt")));
}

// How everybody moves (moves.c): collected from the packages by the first start, read by the next one, made anew when it is damaged or for others
enum { MOVES = 300, MOVES_PACKAGES = 3 };
static uint8_t g_zip[MOVES_PACKAGES][200000];
static uint32_t g_zip_size[MOVES_PACKAGES], g_move_at[MOVES_PACKAGES][MOVES], g_move_size[MOVES_PACKAGES][MOVES];
static void put_number(uint8_t **to, uint32_t v, int n) { while (n-- > 0) { *(*to)++ = (uint8_t)v; v >>= 8; } }
static void zip_with_moves(int k) {
    static uint8_t names[60000];
    uint8_t *to = g_zip[k], *list = names;
    unsigned seed = (unsigned)k + 1;
    for (int i = 0; i < MOVES; i++) {
        char name[60];
        const uint32_t n = (uint32_t)snprintf(name, sizeof name, "somebody%d_%s", i, i % 4 ? "walk_image_1.rgb" : "walk.bcell"), extra = (uint32_t)i % 9, size = 100 + (uint32_t)rand_r(&seed) % 200, at = (uint32_t)(to - g_zip[k]);
        put_number(&to, 0x04034b50, 4); put_number(&to, 0, 14); put_number(&to, size, 4); put_number(&to, size, 4); put_number(&to, n, 2); put_number(&to, extra, 2);
        memcpy(to, name, n); to += n; put_number(&to, 0, (int)extra);
        for (uint32_t j = 0; j < size; j++) *to++ = (uint8_t)rand_r(&seed);
        g_move_at[k][i] = at;
        g_move_size[k][i] = (uint32_t)(to - g_zip[k]) - at;
        put_number(&list, 0x02014b50, 4); put_number(&list, 0, 16); put_number(&list, size, 4); put_number(&list, size, 4); put_number(&list, n, 2); put_number(&list, 0, 12); put_number(&list, at, 4);
        memcpy(list, name, n); list += n;
    }
    const uint32_t from = (uint32_t)(to - g_zip[k]), size = (uint32_t)(list - names);
    memcpy(to, names, size); to += size;
    put_number(&to, 0x06054b50, 4); put_number(&to, 0, 4); put_number(&to, MOVES, 2); put_number(&to, MOVES, 2); put_number(&to, size, 4); put_number(&to, from, 4); put_number(&to, 0, 2);
    g_zip_size[k] = (uint32_t)(to - g_zip[k]);
}
static bool moves_file(int i, RfPackage *p) {
    if (i == 1) return false;                    // (not there)
    p->id = 2000 + i;
    p->size = g_zip_size[i];
    snprintf(p->path, sizeof p->path, "%s/moves-%d", plat_data_dir(), i);
    return true;
}
static int one_start(uint32_t content) {         // in a process of its own: 0 when all is right
    const pid_t child = fork();
    if (!child) {
        uint8_t got[600];
        int wrong = 0;
        moves_start(content, MOVES_PACKAGES, moves_file);
        for (int t = 0; t < 1000 && !moves_get(0, g_move_at[0][0], got, 1); t++) plat_sleep_ms(10);
        for (int k = 0; k < MOVES_PACKAGES; k++) for (int i = 0; i < MOVES; i++) {
            const bool have = k != 1 && i % 4 == 0;
            const uint32_t n = g_move_size[k][i], at = g_move_at[k][i];
            wrong += moves_get(k, at, got, n) != have || (have && memcmp(got, g_zip[k] + at, n));
            wrong += moves_get(k, at + 26, got, 2) != have || (have && memcmp(got, g_zip[k] + at + 26, 2));
            wrong += moves_get(k, at + 10, got, n) || moves_get(k, at + n, got, 1) != (k != 1 && i % 4 == 3 && i + 1 < MOVES);
        }
        _exit(wrong ? 1 : 0);
    }
    int status = 1;
    waitpid(child, &status, 0);
    return status;
}
static void test_moves(void) {
    char path[300];
    for (int k = 0; k < MOVES_PACKAGES; k++) {
        RfPackage p;
        zip_with_moves(k);
        if (!moves_file(k, &p)) continue;
        FILE *f = fopen(p.path, "wb");
        fwrite(g_zip[k], 1, g_zip_size[k], f);
        fclose(f);
    }
    snprintf(path, sizeof path, "%s/app", plat_data_dir());
    mkdir(path, 0777);
    snprintf(path, sizeof path, "%s/app/moves.bin", plat_data_dir());
    remove(path);
    struct stat a, b;
    CHECK(one_start(77) == 0 && stat(path, &a) == 0);
    CHECK(one_start(77) == 0 && stat(path, &b) == 0 && a.st_mtim.tv_nsec == b.st_mtim.tv_nsec && a.st_ino == b.st_ino);           // read, not made
    CHECK(one_start(78) == 0 && stat(path, &b) == 0 && a.st_size == b.st_size);
    FILE *f = fopen(path, "r+b");
    fseek(f, a.st_size / 2, SEEK_SET);
    const int was = fgetc(f);
    fseek(f, a.st_size / 2, SEEK_SET);
    fputc(was ^ 1, f);
    fclose(f);
    CHECK(one_start(78) == 0);
    CHECK(truncate(path, a.st_size / 3) == 0 && one_start(78) == 0);
}

// What a loading reads is kept ready (ready.c): found again in pieces, written once the town is open, gone when the
// content is another one or the game changes a package.
static void test_ready(void) {
    unsigned char data[5000], got[5000];
    char path[300];
    for (int i = 0; i < 5000; i++) data[i] = (unsigned char)(i * 7 >> 3);
    snprintf(path, sizeof path, "%s/app/ready.bin", plat_data_dir());
    remove(path);
    CHECK(!ready_get(1, 0, got, 10));                                        // not started: everything from the card
    ready_start(1234);
    CHECK(!ready_get(1, 0, got, 10));
    ready_add(1, 1000, data + 1000, 100);
    ready_add(1, 1100, data + 1100, 50);                                     // goes on where the last one ended
    ready_add(1, 10, data + 10, 20);
    ready_add(2, 1000, data, 100);
    ready_add(1, 1150, data + 1150, 1000);
    CHECK(ready_get(1, 1050, got, 900) && !memcmp(got, data + 1050, 900));   // across the pieces
    CHECK(ready_get(1, 10, got, 20) && !memcmp(got, data + 10, 20));
    CHECK(ready_get(2, 1000, got, 100) && !memcmp(got, data, 100));
    CHECK(!ready_get(1, 0, got, 20) && !ready_get(1, 25, got, 10) && !ready_get(1, 2100, got, 51) && !ready_get(3, 10, got, 1));
    static unsigned char much[60000];
    for (int i = 0; i < 6; i++) { memset(much, i + 1, sizeof much); ready_add(10 + i, 5, much, sizeof much); }
    // the list of files in a zip is packed; it can be asked for as a whole, or for a part
    static uint8_t names[40000], part[40000];
    for (size_t i = 0; i < sizeof names; i++) names[i] = (uint8_t)("PK\1\2 and a name of a file "[i % 26]);
    ready_add(20, 777, names, sizeof names);
    CHECK(ready_get(20, 777, part, sizeof part) && !memcmp(part, names, sizeof part));
    CHECK(ready_get(20, 777 + 30001, part, 46) && !memcmp(part, names + 30001, 46) && !ready_get(20, 777 + 30001, part, 10000));
    ready_loaded();
    plat_sleep_ms(9500);
    struct stat st;
    CHECK(stat(path, &st) == 0 && st.st_size > 360000 && st.st_size < 375000);          // (the names take next to nothing)
    CHECK(!ready_get(1, 10, got, 20));                                       // the memory is free again
    ready_start(1234);                                                       // the next start
    CHECK(ready_get(1, 1050, got, 900) && !memcmp(got, data + 1050, 900));
    CHECK(ready_get(20, 777 + 1000, part, 39000) && !memcmp(part, names + 1000, 39000) && ready_get(20, 777, part, 40000) && !memcmp(part, names, 40000));
    CHECK(ready_get(13, 5, got, 5000) && got[0] == 4 && got[4999] == 4 && ready_get(2, 1000, got, 100) && !memcmp(got, data, 100));
    ready_start(1235);                                                       // other packages
    CHECK(!ready_get(1, 1050, got, 900));
    ready_drop();
    CHECK(stat(path, &st) != 0);
}

int main(void) {
    bionic_init();
    bionic_register_all();
    test_pack();
    test_index();
    test_unpacking();
    test_old_store();
    test_damage();
    test_game_calls();
    test_throttle();
    test_log();
    test_moves();
    test_ready();
    printf("packages: %d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
