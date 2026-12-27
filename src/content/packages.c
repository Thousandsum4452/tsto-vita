// The game's content packages (see packages.h).
#include "packages.h"
#include "index.h"
#include "pack.h"
#include "in_order.h"
#include "ready.h"
#include "moves.h"
#include "album.h"
#include "small.h"
#include "../android/bionic.h"
#include "../android/readfile.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../server/content.h"
#include "../setup/zip.h"
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

typedef struct {
    char rel[136];               // "GROUP/NAME"
    uint32_t size0, size1;       // bytes of its two files
    uint32_t at;                 // where its "0" starts in g_data
    uint32_t ready;              // 1: unpacked and whole
    uint32_t packed;             // how much its "0" takes there (pack.h); 0: it isn't packed
} Package;

static Package *g_pkg;           // sorted by rel
static int g_n;
static uint8_t *g_data;          // all the "0" files, packed, one after the other
static size_t g_data_size, g_data_cap;
static bool *g_gone;             // the game changed it: no longer answered from here
static bool g_all_ready;
static uint32_t g_main_thread;

// ---- paths -----------------------------------------------------------------------------------------------
static void game_path(char *out, size_t n, const char *rel, const char *file) {
    snprintf(out, n, "%s/app/files/dlc/%s%s%s", plat_data_dir(), rel, file[0] ? "/" : "", file);
}
static void store_path(char *out, size_t n) { snprintf(out, n, "%s/app/packages.bin", plat_data_dir()); }

// The part of a host path after <data>/app/files/dlc/, or NULL
static const char *inside(const char *host) {
    static char prefix[300];
    static size_t len;
    if (!len) len = (size_t)snprintf(prefix, sizeof prefix, "%s/app/files/dlc/", plat_data_dir());
    return !strncmp(host, prefix, len) && host[len] ? host + len : NULL;
}

// ---- the store: packages.bin -------------------------------------------------------------------------------
// Head, then the Package records, then the "0" files. It counts for one index: another index (new content), and
// everything is checked again. (Up to 0.2.9 the "0" files were not packed: 30 MB. Such a store is read and written anew.)
typedef struct {
    char magic[8];
    char index[160];
    uint32_t index_size, count, data_size;
    uint32_t crc;                // of the records and the "0" files: a damaged store is made again, not believed
} StoreHead;
#define STORE_MAGIC "TSTOPKG2"
#define OLD_MAGIC "TSTOPKG1"                      // its Package records end before `packed`

static uint32_t g_crc;           // of the packages and their lists
static uint32_t store_crc(size_t record) {
    uint32_t c = (uint32_t)crc32(0, (const Bytef *)g_pkg, (uInt)((size_t)g_n * record));
    return g_crc = (uint32_t)crc32(c, g_data, (uInt)g_data_size);
}

static bool read_all(int h, void *buf, size_t n) {
    for (size_t got = 0; got < n;) {
        int k = plat_read(h, (char *)buf + got, n - got);
        if (k <= 0) return false;
        got += (size_t)k;
    }
    return true;
}

static bool write_all(int h, const void *buf, size_t n) {
    for (size_t done = 0; done < n;) {
        size_t piece = n - done < 256 * 1024 ? n - done : 256 * 1024;
        if (plat_write(h, (const char *)buf + done, piece) != (int)piece) return false;
        done += piece;
    }
    return true;
}

static void forget_all(void) {
    free(g_pkg);
    free(g_data);
    free(g_gone);
    g_pkg = NULL;
    g_data = NULL;
    g_gone = NULL;
    g_n = 0;
    g_data_size = g_data_cap = 0;
    g_all_ready = false;
}

// Keeps a package's "0" in g_data, packed
static bool keep_index(Package *p, const void *d, size_t n) {
    if (g_data_size + n > g_data_cap) {
        size_t bigger = (g_data_size + n) * 3 / 2 + (1 << 20);
        uint8_t *more = realloc(g_data, bigger);
        if (!more) return false;
        g_data = more;
        g_data_cap = bigger;
    }
    p->at = (uint32_t)g_data_size;
    p->size0 = (uint32_t)n;
    p->packed = (uint32_t)pack(g_data + g_data_size, n, d, n);
    if (!p->packed) memcpy(g_data + g_data_size, d, n);
    g_data_size += p->packed ? p->packed : n;
    return true;
}
static void no_spare_room(void) {
    uint8_t *fit = g_data_size && g_data_cap > g_data_size ? realloc(g_data, g_data_size) : NULL;
    if (fit) { g_data = fit; g_data_cap = g_data_size; }
}

static void store_save(const char *index, uint32_t index_size);
static bool store_load(const char *index, uint32_t index_size) {
    char path[300];
    store_path(path, sizeof path);
    int h = plat_open(path, false);
    if (h < 0) return false;
    int64_t size = plat_size(h);                 // (before reading: it goes back to the start)
    StoreHead head;
    bool ok = read_all(h, &head, sizeof head), old = ok && !memcmp(head.magic, OLD_MAGIC, 8);
    size_t record = old ? offsetof(Package, packed) : sizeof(Package);
    ok = ok && (old || !memcmp(head.magic, STORE_MAGIC, 8)) && !strncmp(head.index, index, sizeof head.index) &&
         head.index_size == index_size && head.count > 0 && head.count < 100000 &&
         size == (int64_t)(sizeof head + head.count * record + head.data_size);
    if (ok) {
        g_n = (int)head.count;
        g_data_size = g_data_cap = head.data_size;
        g_pkg = calloc(head.count, sizeof *g_pkg);
        g_data = malloc(g_data_size ? g_data_size : 1);
        ok = g_pkg && g_data && read_all(h, g_pkg, head.count * record) && read_all(h, g_data, g_data_size) && store_crc(record) == head.crc;
        if (!ok) LOGW("content", "%s is damaged: checking the packages again", path);
        for (int i = g_n - 1; ok && old && i > 0; i--) memmove(&g_pkg[i], (char *)g_pkg + (size_t)i * record, record);
        for (int i = 0; ok && i < g_n; i++) {
            Package *p = &g_pkg[i];
            if (old) p->packed = 0;
            ok = p->at <= g_data_size && (p->packed ? p->packed : p->size0) <= g_data_size - p->at;
        }
        if (!ok) forget_all();
    }
    plat_close(h);
    if (ok && old) {
        uint8_t *plain = g_data;
        g_data = NULL;
        g_data_size = g_data_cap = 0;
        for (int i = 0; ok && i < g_n; i++) if (g_pkg[i].size0) ok = keep_index(&g_pkg[i], plain + g_pkg[i].at, g_pkg[i].size0);
        free(plain);
        no_spare_room();
        if (ok) store_save(index, index_size); else forget_all();
    }
    return ok;
}

// Is the unpacked content still what the store says? Someone may have deleted or replaced the folder since. A look at
// 8 packages all over the list shows that; looking at every one is what the store is there to avoid.
static bool store_fits(void) {
    for (int k = 0; k < 8; k++) {
        const Package *p = &g_pkg[(size_t)k * (size_t)g_n / 8];
        char path[400];
        if (!p->ready) continue;
        game_path(path, sizeof path, p->rel, "1");
        int h = plat_open(path, false);
        int64_t size = h >= 0 ? plat_size(h) : -1;
        if (h >= 0) plat_close(h);
        if (size == (int64_t)p->size1) continue;
        LOGW("content", "%s is not as the last start left it: checking all the packages again", p->rel);
        forget_all();
        return false;
    }
    return true;
}

static void store_save(const char *index, uint32_t index_size) {
    char path[300], tmp[310];
    store_path(path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    int h = plat_open(tmp, true);
    if (h < 0) { LOGW("content", "cannot write %s", tmp); return; }
    StoreHead head;
    memset(&head, 0, sizeof head);
    memcpy(head.magic, STORE_MAGIC, 8);
    snprintf(head.index, sizeof head.index, "%s", index);
    head.index_size = index_size;
    head.count = (uint32_t)g_n;
    head.data_size = (uint32_t)g_data_size;
    head.crc = store_crc(sizeof(Package));
    bool ok = write_all(h, &head, sizeof head) && write_all(h, g_pkg, (size_t)g_n * sizeof *g_pkg) && write_all(h, g_data, g_data_size);
    plat_close(h);
    remove(path);
    if (!ok || rename(tmp, path) != 0) { LOGW("content", "cannot write %s (memory card full?)", path); remove(tmp); }
}

// ---- one package --------------------------------------------------------------------------------------------
// The whole of a small file, or NULL
static uint8_t *read_file(const char *path, size_t *n) {
    int h = plat_open(path, false);
    if (h < 0) return NULL;
    int64_t size = plat_size(h);
    uint8_t *d = size > 0 && size < (32 << 20) ? malloc((size_t)size) : NULL;
    if (d && !read_all(h, d, (size_t)size)) { free(d); d = NULL; }
    plat_close(h);
    if (d) *n = (size_t)size;
    return d;
}

typedef enum { THERE, DAMAGED, NOT_THERE } State;

// Is it unpacked and whole? "0" must have the CRC the index gives; "1" must end the way a zip ends (a "1" that
// was cut short does not), which is seen from its last bytes: reading all 870 MB would take minutes.
static State check_unpacked(const IndexPackage *ip, Package *p) {
    char path[400];
    size_t n = 0;
    game_path(path, sizeof path, ip->rel, "0");
    uint8_t *d = read_file(path, &n);
    if (!d) return NOT_THERE;
    bool ok = (uint32_t)crc32(0, d, (uInt)n) == ip->crc;
    game_path(path, sizeof path, ip->rel, "1");
    int h = ok ? plat_open(path, false) : -1;
    ok = ok && h >= 0;
    if (h >= 0) {
        uint8_t end[1024];
        int64_t size = plat_size(h);
        size_t k = size < (int64_t)sizeof end ? (size_t)(size > 0 ? size : 0) : sizeof end;
        ok = k >= 22 && plat_seek(h, size - (int64_t)k) && read_all(h, end, k) && content_is_zip_end(end, k);
        p->size1 = (uint32_t)size;
        plat_close(h);
    }
    if (ok) ok = keep_index(p, d, n);
    free(d);
    return ok ? THERE : DAMAGED;
}

typedef struct {
    int h;
    PackagesProgress cb;
    void *user;
    const char *what;
    uint64_t done, total;        // bytes, over all packages to unpack
    bool stopped, write_failed;
} Out;

static bool to_handle(const void *data, size_t n, void *ctx) {
    Out *o = ctx;
    if (!write_all(o->h, data, n)) { o->write_failed = true; return false; }
    o->done += n;
    if (o->cb && !o->cb(o->what, o->total ? (float)((double)o->done / (double)o->total) : 0, o->user)) o->stopped = true;
    return !o->stopped;
}

// A video package's content also goes into dlc/ itself, as the game does it ("unzip" in the index)
static void unzip_beside(const char *one) {
    Zip z;
    if (!zip_open(&z, one)) return;
    for (int i = 0; i < z.count; i++) {
        char dest[400];
        if (strchr(z.entries[i].name, '/') || strstr(z.entries[i].name, "..")) continue;
        game_path(dest, sizeof dest, z.entries[i].name, "");
        zip_extract(&z, &z.entries[i], dest, NULL, NULL);
    }
    zip_close(&z);
}

// The package's folder, and GROUP when it is the first one in it
static void make_folder(const char *rel) {
    char path[400];
    game_path(path, sizeof path, rel, "");
    if (mkdir(path, 0777) == 0 || errno == EEXIST) return;
    char *slash = strrchr(path, '/');
    *slash = 0;
    bool made = mkdir(path, 0777) == 0;
    *slash = '/';
    if (made && mkdir(path, 0777) == 0) return;
    game_path(path, sizeof path, rel, "0");
    mkdirs_for(path);
}

// From its zip on the card. "0" is written last: with it in place the game (and check_unpacked) takes the package
// for complete, so an interrupted one must not have it.
static bool unpack(const IndexPackage *ip, Package *p, Out *o, bool damaged) {
    char src[512], path0[400], path1[400];
    snprintf(src, sizeof src, "%s/dlc/%s.zip", plat_data_dir(), ip->rel);
    Zip z;
    if (!zip_open(&z, src)) {                    // not in its place: elsewhere under dlc?
        char name[200];
        zip_close(&z);
        snprintf(name, sizeof name, "/%s.zip", ip->rel);
        if (content_find(name, src, sizeof src, NULL, 0) != CONTENT_FOUND || !zip_open(&z, src)) { zip_close(&z); return false; }
    }
    const ZipEntry *e0 = zip_find(&z, "0"), *e1 = zip_find(&z, "1");
    size_t n0 = 0;
    void *d0 = e0 && e1 && e0->size < (32 << 20) ? zip_read(&z, e0, &n0) : NULL;
    bool ok = d0 && (uint32_t)crc32(0, d0, (uInt)n0) == ip->crc;
    if (ok) {
        game_path(path0, sizeof path0, ip->rel, "0");
        game_path(path1, sizeof path1, ip->rel, "1");
        make_folder(ip->rel);
        if (damaged) remove(path0);
        ok = (o->h = plat_open(path1, true)) >= 0;
        if (ok) {
            ok = zip_stream(&z, e1, to_handle, o);
            plat_close(o->h);
            p->size1 = e1->size;
        } else o->write_failed = true;
        if (ok && ip->unzip) unzip_beside(path1);
        int h = ok ? plat_open(path0, true) : -1;
        if (ok) ok = h >= 0 && write_all(h, d0, n0);
        if (h >= 0) plat_close(h);
        if (ok) ok = keep_index(p, d0, n0);
        if (!ok) remove(path0);
    } else {
        LOGW("content", "%s is not the package EA's index describes (damaged download?)", src);
    }
    free(d0);
    zip_close(&z);
    return ok;
}

// ---- for the game's file calls -----------------------------------------------------------------------------------
// The first package whose name starts with the len bytes at s, or -1. Sorted, so by halving.
static int first_with(const char *s, size_t len) {
    int lo = 0, hi = g_n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (strncmp(g_pkg[mid].rel, s, len) < 0) lo = mid + 1; else hi = mid;
    }
    return lo < g_n && !strncmp(g_pkg[lo].rel, s, len) ? lo : -1;
}

// tail: a path inside dlc/. The package it is in (GROUP/NAME...), or -1; *file: what follows GROUP/NAME/
static int package_of(const char *tail, const char **file) {
    const char *a = strchr(tail, '/'), *b = a ? strchr(a + 1, '/') : NULL;
    if (!a || !a[1]) return -1;
    size_t len = b ? (size_t)(b - tail) : strlen(tail);
    *file = b ? b + 1 : "";
    for (int i = first_with(tail, len); i >= 0 && i < g_n && !strncmp(g_pkg[i].rel, tail, len); i++)
        if (!g_pkg[i].rel[len]) return g_pkg[i].ready && !g_gone[i] ? i : -1;
    return -1;
}

// tail names a whole GROUP of ours: its first package, or -1
static int group_of(const char *tail, char *prefix, size_t n) {
    size_t len = strlen(tail);
    if (len && tail[len - 1] == '/') len--;
    if (memchr(tail, '/', len) || len + 2 > n) return -1;
    snprintf(prefix, n, "%.*s/", (int)len, tail);
    return first_with(prefix, len + 1);
}

static bool usable(int i) { return g_pkg[i].ready && !g_gone[i]; }

static KnownFile known_stat(const char *host, uint64_t *size) {
    const char *tail = inside(host), *file;
    char prefix[140];
    if (!tail) return FILE_NOT_KNOWN;
    int i = package_of(tail, &file);
    if (i >= 0) {
        if (!file[0]) return FILE_IS_FOLDER;
        if (strcmp(file, "0") && strcmp(file, "1")) return FILE_NOT_KNOWN;
        *size = file[0] == '0' ? g_pkg[i].size0 : g_pkg[i].size1;
        return FILE_IS_FILE;
    }
    for (i = group_of(tail, prefix, sizeof prefix); i >= 0 && i < g_n && !strncmp(g_pkg[i].rel, prefix, strlen(prefix)); i++)
        if (usable(i)) return FILE_IS_FOLDER;
    return FILE_NOT_KNOWN;
}

// The dlc folder itself (its GROUPs; only when every package is ready, else the card's own list) or a GROUP (its
// packages). The game reads both at every start, to delete packages that are no longer in its index.
static bool known_next(const char *folder, int *at, char *name, size_t n) {
    char with_slash[520], prefix[140];
    snprintf(with_slash, sizeof with_slash, "%s/x", folder);
    const char *tail = inside(folder), *root = inside(with_slash);
    if (!tail && root && !strcmp(root, "x")) {
        if (!g_all_ready) return false;
        for (int i = *at; i < g_n; i++) {
            size_t len = strcspn(g_pkg[i].rel, "/") + 1;
            if (!usable(i)) continue;
            snprintf(name, n, "%.*s", (int)len - 1, g_pkg[i].rel);
            while (i < g_n && !strncmp(g_pkg[i].rel, name, len - 1) && g_pkg[i].rel[len - 1] == '/') i++;
            *at = i;
            return true;
        }
        return false;
    }
    int first = tail ? group_of(tail, prefix, sizeof prefix) : -1;
    if (first < 0) return false;
    for (int i = *at > first ? *at : first; i < g_n && !strncmp(g_pkg[i].rel, prefix, strlen(prefix)); i++) {
        if (!usable(i)) continue;
        snprintf(name, n, "%s", g_pkg[i].rel + strlen(prefix));
        *at = i + 1;
        return true;
    }
    return false;
}

static int g_read_in;            // "0" files read on the game's worker thread
static uint64_t g_read_in_at;

static FILE *known_open(const char *host) {
    const char *tail = inside(host), *file;
    int i = tail ? package_of(tail, &file) : -1;
    if (i >= 0 && !strcmp(file, "1")) return rf_open_content(i, host, g_pkg[i].size1);
    if (i < 0 || strcmp(file, "0") || !g_data) return NULL;
    if (plat_thread_id() != g_main_thread) { __atomic_add_fetch(&g_read_in, 1, __ATOMIC_RELAXED); g_read_in_at = plat_ms(); }
    const Package *p = &g_pkg[i];
    if (!p->packed) return rf_open_memory(g_data + p->at, p->size0, false);
    uint8_t *list = malloc(p->size0);
    if (list && pack_open(list, p->size0, g_data + p->at, p->packed)) return rf_open_memory(list, p->size0, true);
    LOGW("content", "the list of %s is damaged here: it comes from the card", p->rel);
    free(list);
    return NULL;
}

static void drop_store(void) {
    static bool dropped;
    char path[300];
    if (dropped) return;
    dropped = true;
    store_path(path, sizeof path);
    remove(path);                                // the next start checks every package again
}

static pthread_mutex_t g_waiting_mtx = PTHREAD_MUTEX_INITIALIZER;
static int g_waiting;            // packages the game got from the server and has not begun to unpack yet

static void known_changed(const char *host) {
    const char *tail = inside(host), *file = "";
    if (!tail) return;
    size_t len = strlen(tail);
    if (len > 2 && !strcmp(tail + len - 2, "/0")) {               // unpacking a package begins with its "0"
        pthread_mutex_lock(&g_waiting_mtx);
        if (g_waiting) g_waiting--;
        pthread_mutex_unlock(&g_waiting_mtx);
    }
    int i = package_of(tail, &file);
    if (i < 0) return;
    g_gone[i] = true;
    rf_forget(i);
    LOGW("content", "the game changes %s itself", g_pkg[i].rel);
    drop_store();
    ready_drop();
    in_order_drop();
    moves_drop();
}
static bool known_piece(int id, uint32_t at, void *to, size_t n) { return ready_get(id, at, to, n) || moves_get(id, at, to, n); }
static bool file_of(int i, RfPackage *p) {
    if (i < 0 || i >= g_n || !usable(i)) return false;
    p->id = i;
    p->size = g_pkg[i].size1;
    game_path(p->path, sizeof p->path, g_pkg[i].rel, "1");
    return true;
}
void packages_in_play(void) {
    ready_loaded();
    in_order_loaded();
    if (g_n) moves_start(g_crc, g_n, file_of);
}

static void known_open_failed(const char *host) {
    const char *tail = inside(host), *file = "";
    int i = tail ? package_of(tail, &file) : -1;
    if (i < 0 || strcmp(file, "1")) return;
    g_gone[i] = true;
    LOGE("content", "%s was unpacked, but cannot be opened now: the next start checks every package again", g_pkg[i].rel);
    drop_store();
}

bool packages_find(const char *part, char *path, size_t n) {
    for (int i = 0; i < g_n; i++) if (g_pkg[i].ready && strstr(g_pkg[i].rel, part)) { game_path(path, n, g_pkg[i].rel, "1"); return true; }
    return false;
}

// A language's files are named like the English ones, with its letters in place of "en". The game asks for these two at its start
bool packages_language(const char *lang) {
    static const char *const parts[] = { "/textpools-en-", "/OriginRebrandMenu-en-" };
    for (size_t k = 0; k < sizeof parts / sizeof *parts; k++) {
        bool found = false;
        for (int i = 0; i < g_n && !found; i++) {
            const char *at = strstr(g_pkg[i].rel, parts[k]);
            if (!at) continue;
            char rel[200], path[512];
            snprintf(rel, sizeof rel, "%.*s-%s-%s.zip", (int)(at - g_pkg[i].rel + strlen(parts[k]) - 4), g_pkg[i].rel, lang, at + strlen(parts[k]));
            found = content_find(rel, path, sizeof path, NULL, 0) == CONTENT_FOUND;
        }
        if (!found) return false;
    }
    return true;
}

void packages_release(void) {
    if (!g_data) return;
    uint8_t *d = g_data;
    g_data = NULL;
    free(d);
    LOGI("content", "the package lists are no longer needed: %u KB freed", (unsigned)(g_data_size >> 10));
}

bool packages_loading(int *done, int *total) {
    *done = __atomic_load_n(&g_read_in, __ATOMIC_RELAXED);
    *total = g_n;
    return g_n && *done > 0 && *done < g_n && plat_ms() - g_read_in_at < 3000;
}

void packages_before_delivery(void) {
    enum { MOST = 16, PATIENCE_MS = 5000 };      // the game asks again after 10 to 16 seconds (bench): stay well below
    uint64_t t0 = plat_ms();
    for (;; plat_sleep_ms(20)) {
        pthread_mutex_lock(&g_waiting_mtx);
        if (plat_ms() - t0 > PATIENCE_MS) g_waiting = 0;          // it isn't unpacking now: count anew
        bool go = g_waiting < MOST;
        if (go) g_waiting++;
        pthread_mutex_unlock(&g_waiting_mtx);
        if (go) return;
    }
}

// ---- all of them ----------------------------------------------------------------------------------------------
// The one file in an index zip, as text; free() it
static char *index_text(const char *path) {
    Zip z;
    char *text = NULL;
    size_t n = 0;
    if (zip_open(&z, path) && z.count > 0) {
        char *d = zip_read(&z, &z.entries[0], &n);
        if (d && (text = malloc(n + 1))) { memcpy(text, d, n); text[n] = 0; }
        free(d);
    }
    zip_close(&z);
    return text;
}

// The index the game will choose from the master index: its name ("dlc/DLCIndex-v4_69_....zip"), where it is, and
// its size. false: not on the card.
typedef struct { char name[160], path[400]; uint32_t size; } GameIndex;
static bool find_index(GameIndex *ix) {
    snprintf(ix->path, sizeof ix->path, "%s/dlc/DLCIndex.zip", plat_data_dir());
    char *xml = index_text(ix->path);
    bool ok = xml && index_pick(xml, ix->name, sizeof ix->name);
    free(xml);
    if (!ok) return false;
    snprintf(ix->path, sizeof ix->path, "%s/%s", plat_data_dir(), ix->name);
    int h = plat_open(ix->path, false);
    if (h < 0) return false;
    ix->size = (uint32_t)plat_size(h);
    plat_close(h);
    return true;
}

// Step 1: which of them are unpacked already? Fills in ready and damaged; returns the bytes the others will take.
static uint64_t check_all(const IndexPackage *list, bool *damaged, PackagesProgress cb, void *user, PackagesResult *r) {
    uint64_t need = 0;
    int bad = 0;
    for (int i = 0; i < g_n && !r->stopped; i++) {
        if (g_pkg[i].ready) continue;
        State s = check_unpacked(&list[i], &g_pkg[i]);
        g_pkg[i].ready = s == THERE;
        damaged[i] = s == DAMAGED;
        if (damaged[i] && bad++ < 10) LOGW("content", "%s is unpacked but not whole (a crash while installing?)", list[i].rel);
        if (s != THERE) need += (uint64_t)list[i].unpacked_kb << 10;
        if (cb && i % 8 == 0) r->stopped = !cb("Checking the game's content", (float)i / (float)g_n, user);
    }
    if (bad) LOGW("content", "%d packages are not whole: they are unpacked again", bad);
    return need;
}

// Step 2: unpacks the others. false: writing to the card failed.
static bool unpack_all(const IndexPackage *list, const bool *damaged, uint64_t need, PackagesProgress cb, void *user, PackagesResult *r) {
    uint64_t total = 0, avail = 0, spare = 64u << 20;
    char where[300];
    snprintf(where, sizeof where, "%s/app", plat_data_dir());
    if (need && plat_disk_space(where, &total, &avail) && avail < need + spare) {
        r->need_mb = (unsigned)((need + spare) >> 20);
        r->free_mb = (unsigned)(avail >> 20);
        LOGW("content", "not enough free space to unpack: %u MB needed, %u MB free", r->need_mb, r->free_mb);
        return true;
    }
    Out o = { .h = -1, .cb = cb, .user = user, .what = "Unpacking the game's content (once)", .total = need };
    for (int i = 0; i < g_n && !o.stopped && !o.write_failed; i++) {
        if (g_pkg[i].ready) continue;
        uint64_t before = o.done;
        g_pkg[i].ready = unpack(&list[i], &g_pkg[i], &o, damaged[i]);
        o.done = before + ((uint64_t)list[i].unpacked_kb << 10);
        if (g_pkg[i].ready) { r->unpacked++; r->repaired += damaged[i]; }
    }
    r->stopped = o.stopped;
    if (o.write_failed) LOGE("content", "writing to the memory card failed while unpacking");
    return !o.write_failed;
}

// missing-content.txt: every package that is not on the card, for the user to copy there.
// No such file when none is missing.
static void write_missing(const IndexPackage *list, int missing) {
    char path[300];
    snprintf(path, sizeof path, "%s/missing-content.txt", plat_data_dir());
    if (!missing) { remove(path); return; }
    FILE *f = fopen(path, "w");
    if (!f) return;
    int told = 0;
    for (int i = 0; i < g_n; i++) {
        if (g_pkg[i].ready) continue;
        fprintf(f, "%s.zip\n", list[i].rel);
        if (told++ < 10) LOGW("content", "not on the memory card: %s.zip", list[i].rel);
    }
    if (told > 10) LOGW("content", "... and %d more (all of them are in missing-content.txt)", told - 10);
    fclose(f);
}

void packages_prepare(PackagesProgress cb, void *user, PackagesResult *r) {
    memset(r, 0, sizeof *r);
    forget_all();
    g_main_thread = plat_thread_id();
    g_known_files = (KnownFiles){ known_stat, known_next, known_open, known_open_failed, known_changed, known_piece, ready_add, album_piece, album_keep_piece, in_order_way_home, in_order_get, in_order_add };
    uint64_t t0 = plat_ms();
    GameIndex ix;
    if (!find_index(&ix)) { LOGW("content", "no content index on the memory card: dlc/DLCIndex.zip or the 4.69 index it names isn't there"); return; }

    // Known from an earlier start? Then only what was missing then is looked at again
    int left = 0;
    bool from_store = store_load(ix.name, ix.size) && store_fits();
    for (int i = 0; i < g_n; i++) left += !g_pkg[i].ready;
    if (from_store && !left) {
        r->total = r->ready = g_n;
        g_gone = calloc((size_t)g_n + 1, sizeof *g_gone);
        g_all_ready = true;
        LOGI("content", "%d packages ready (%u KB of lists read in %llu ms)", g_n, (unsigned)(g_data_size >> 10),
             (unsigned long long)(plat_ms() - t0));
        ready_start(g_crc); in_order_start(g_crc);
        album_start(g_crc);
        small_start(g_crc);
        return;
    }

    char *xml = index_text(ix.path);
    IndexPackage *list = NULL;
    int n = xml ? index_packages(xml, &list) : 0;
    free(xml);
    if (from_store && n != g_n) { from_store = false; forget_all(); }
    if (!from_store) {
        g_pkg = calloc((size_t)n + 1, sizeof *g_pkg);
        g_n = left = n;
        for (int i = 0; i < n; i++) snprintf(g_pkg[i].rel, sizeof g_pkg[i].rel, "%s", list[i].rel);
    }
    g_gone = calloc((size_t)n + 1, sizeof *g_gone);
    r->total = n;
    LOGI("content", "the game uses %d packages (%s); checking %d", n, ix.name, left);

    bool *damaged = calloc((size_t)n + 1, sizeof *damaged);
    uint64_t need = check_all(list, damaged, cb, user, r);
    bool written = r->stopped || unpack_all(list, damaged, need, cb, user, r);
    for (int i = 0; i < n; i++) r->ready += g_pkg[i].ready ? 1 : 0;
    bool looked = !r->stopped && !r->need_mb && written;                      // was every one looked for?
    r->missing = looked ? n - r->ready : 0;
    if (looked) write_missing(list, r->missing);
    g_all_ready = n && r->ready == n;
    no_spare_room();
    if (n) store_save(ix.name, ix.size);
    if (g_all_ready) { ready_start(g_crc); in_order_start(g_crc); album_start(g_crc); small_start(g_crc); }
    LOGI("content", "%d of %d packages ready: %d unpacked now, %d of them repaired, %d not on the card (%llu s)", r->ready, n,
         r->unpacked, r->repaired, r->missing, (unsigned long long)((plat_ms() - t0) / 1000));
    free(damaged);
    free(list);
}
