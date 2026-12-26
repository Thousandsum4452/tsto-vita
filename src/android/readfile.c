// The files the game reads: its content packages, its own resources.
//
// Up to 0.2.5 these were the C library's FILEs. That library reads a file in pieces of 1 KB, whatever is asked for, and
// opening one looks its path up twice, at 5 to 10 ms each on a big card. The game opens some 470 packages on its way
// to the town, and jumps about in each of them for a few bytes at a time. So here:
//   - a big piece goes straight from the card to where the game wants it;
//   - small ones come out of a window on the file that is read at once: 8 KB, or 32 KB when the reading goes on where
//     the last window ended. All the files share a few windows;
//   - in play, what comes from the packages is kept in pieces of 16 KB, those used last, some megabytes of them ("pieces" below);
//   - a package's file is only opened once something has to come from the card: what the last loading read from it is
//     kept ready in one file (g_known_files.ready, src/content/ready.c).
#include "readfile.h"
#include "bionic.h"
#include "spare.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

enum { FILES = 1536, WINDOWS = 16, WINDOW = 32 * 1024, FIRST = 8 * 1024, BIG = 16 * 1024 };

typedef struct {
    bool used, eof, error;
    bool own_memory;                             // to be freed
    bool broken;                                 // something that was written to it is lost: there was no memory
    bool writes;                                 // it can be written, too: `memory` has room for `room` bytes
    int h;                                       // on the card, -1 not opened (yet)
    int id;                                      // of a content package, -1 for another file
    int pushed;                                  // ungetc()'s character, -1 none
    char *path;                                  // to open it later
    const uint8_t *memory;                       // or it is all in memory
    uint32_t size, at, room;
} ReadFile;
static ReadFile g_files[FILES];
static pthread_mutex_t g_files_lock = PTHREAD_MUTEX_INITIALIZER;

typedef struct { const ReadFile *of; uint32_t at, size, used_at; uint8_t *data; } Window;
static Window g_windows[WINDOWS];
static uint32_t g_window_clock;
static pthread_mutex_t g_windows_lock = PTHREAD_MUTEX_INITIALIZER;

static struct { uint32_t opens, reads, open_us, read_us, read_bytes_kb, ready_bytes, ahead_bytes; } g_card;
#define COUNT(what, n) __atomic_add_fetch(&g_card.what, (uint32_t)(n), __ATOMIC_RELAXED)

static ReadFile *rf(const FILE *f) { return (ReadFile *)(uintptr_t)f; }
bool rf_is(const FILE *f) {
    uintptr_t off = (uintptr_t)f - (uintptr_t)g_files;
    return off < sizeof g_files && off % sizeof(ReadFile) == 0 && rf(f)->used;
}

static FILE *make(int h, int id, const char *path, const void *memory, uint32_t size) {
    static int next;
    char *copy = path ? strdup(path) : NULL;
    pthread_mutex_lock(&g_files_lock);
    for (int k = 0; k < FILES; k++) {
        ReadFile *r = &g_files[next = (next + 1) % FILES];
        if (r->used) continue;
        *r = (ReadFile){ .used = true, .h = h, .id = id, .pushed = -1, .path = copy, .memory = memory, .size = size };
        pthread_mutex_unlock(&g_files_lock);
        return (FILE *)(void *)r;
    }
    pthread_mutex_unlock(&g_files_lock);
    free(copy);
    LOGE("file", "more than %d files open at once", FILES);
    return NULL;
}

static int card_open(const char *host) {
    uint64_t t0 = plat_us();
    int h = plat_open(host, false);
    COUNT(opens, 1);
    COUNT(open_us, plat_us() - t0);
    work_end(WORK_FILES, t0, 0);
    work_file(host);
    return h;
}

FILE *rf_open(const char *host) {
    int h = card_open(host);
    if (h < 0) return NULL;
    int64_t size = plat_size(h);
    FILE *f = size >= 0 && size < INT32_MAX ? make(h, -1, NULL, NULL, (uint32_t)size) : NULL;
    if (!f) plat_close(h);
    return f;
}
FILE *rf_open_later(const char *host, uint32_t size) { return make(-1, -1, host, NULL, size); }
FILE *rf_open_content(int id, const char *host, uint32_t size) { return make(-1, id, host, NULL, size); }
FILE *rf_open_memory(const void *data, size_t n, bool give) {
    FILE *f = make(-1, -1, NULL, data, (uint32_t)n);
    if (f) rf(f)->own_memory = give;
    else if (give) heap_give((void *)(uintptr_t)data);
    return f;
}

FILE *rf_new(void) {
    enum { ROOM = 4096 };
    void *room = heap_take(ROOM);
    FILE *f = room ? rf_open_memory(room, 0, false) : NULL;
    if (f) { rf(f)->writes = true; rf(f)->room = ROOM; }
    else heap_give(room);
    return f;
}
size_t rf_write(FILE *f, const void *data, size_t n) {
    ReadFile *r = rf(f);
    if (!r->writes || r->broken || n > INT32_MAX || r->at + n > INT32_MAX) return 0;
    if (r->at + n > r->room) {
        // A town of 3 MB is written this way, when the heap may be full: from wherever there is some, and only as much as it takes
        const uint32_t least = (uint32_t)(r->at + n);
        uint32_t room = least + (least < (1u << 20) ? least / 2 : 256u << 10);
        uint8_t *more = heap_take(room);
        if (!more) more = heap_take(room = least);
        if (!more) { r->error = r->broken = true; LOGE("file", "no memory for a file of %u KB", (unsigned)(least >> 10)); return 0; }
        memcpy(more, r->memory, r->size);
        heap_give((void *)(uintptr_t)r->memory);
        r->memory = more;
        r->room = room;
    }
    uint8_t *to = (uint8_t *)(uintptr_t)r->memory;
    if (r->at > r->size) memset(to + r->size, 0, r->at - r->size);           // (it was moved to behind its end)
    memcpy(to + r->at, data, n);
    r->at += (uint32_t)n;
    if (r->at > r->size) r->size = r->at;
    r->pushed = -1;
    return n;
}
void *rf_take(FILE *f, size_t *size) {
    ReadFile *r = rf(f);
    void *data = r->broken ? NULL : (void *)(uintptr_t)r->memory;             // (half a file is worse than none)
    if (!data) heap_give((void *)(uintptr_t)r->memory);
    *size = r->size;
    r->memory = NULL;
    r->own_memory = r->writes = false;
    r->size = 0;
    return data;
}

int rf_close(FILE *f) {
    ReadFile *r = rf(f);
    pthread_mutex_lock(&g_windows_lock);
    for (int i = 0; i < WINDOWS; i++) if (g_windows[i].of == r) g_windows[i].of = NULL;
    pthread_mutex_unlock(&g_windows_lock);
    if (r->h >= 0) plat_close(r->h);
    free(r->path);
    if (r->own_memory || r->writes) heap_give((void *)(uintptr_t)r->memory);
    pthread_mutex_lock(&g_files_lock);
    r->used = false;
    pthread_mutex_unlock(&g_files_lock);
    return 0;
}

// ---- the card ----------------------------------------------------------------------------------------------------
// The game keeps the files of 50 packages open. People and buildings from more of them than that stand side by side in a late town, and then it closes and
// opens them all the time, 3 to 10 ms each. So a package's file that was opened stays open here, whatever the game does with its own.
enum { KEPT_OPEN = 96, PACKAGES = 4096 };
static struct { int id, h, users; uint32_t used_at; } g_open[KEPT_OPEN];     // `users` read from it just now
static int g_opens, g_most_open = KEPT_OPEN;     // the first so many are in use. (Fewer, when the console doesn't give that many)
static uint32_t g_open_clock;
static pthread_mutex_t g_open_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_changes[PACKAGES];                 // packages whose file is being changed: always from the card, and closed after that

static void drop_open(int k) { plat_close(g_open[k].h); g_open[k] = g_open[--g_opens]; }
static int find_open(int id) {
    for (int k = 0; k < g_opens; k++) if (g_open[k].id == id) return k;
    return -1;
}
static int oldest_open(void) {                   // that nobody reads from, or -1
    int oldest = -1;
    for (int k = 0; k < g_opens; k++) if (!g_open[k].users && (oldest < 0 || g_open[k].used_at < g_open[oldest].used_at)) oldest = k;
    return oldest;
}
static int package_open(int id, const char *path) {                          // to be given back with package_done()
    pthread_mutex_lock(&g_open_lock);
    int k = find_open(id), h = -1;
    if (k < 0) {
        pthread_mutex_unlock(&g_open_lock);      // (opening takes a while, and others needn't wait for it)
        h = card_open(path);
        pthread_mutex_lock(&g_open_lock);
        if (h < 0 && g_opens > 8) {              // too many are open, maybe: with fewer, and once more
            g_most_open = g_opens / 2;
            for (int old; g_opens > g_most_open && (old = oldest_open()) >= 0; ) drop_open(old);
            h = card_open(path);
        }
        k = find_open(id);                       // (somebody else was as fast)
        if (k >= 0) { if (h >= 0) plat_close(h); }
        else if (h >= 0) {
            if (g_opens >= g_most_open && (k = oldest_open()) >= 0) drop_open(k);
            if (g_opens < KEPT_OPEN && !g_changes[id]) { k = g_opens++; g_open[k].id = id; g_open[k].h = h; g_open[k].users = 0; }
            else k = -1;
        }
    }
    if (k >= 0) { h = g_open[k].h; g_open[k].users++; g_open[k].used_at = ++g_open_clock; }
    pthread_mutex_unlock(&g_open_lock);
    return h;
}
static void package_done(int id, int h) {
    pthread_mutex_lock(&g_open_lock);
    const int k = find_open(id);
    if (k >= 0 && g_open[k].h == h) {
        if (--g_open[k].users == 0 && g_changes[id]) drop_open(k);
    } else if (h >= 0) plat_close(h);            // (one that found no place)
    pthread_mutex_unlock(&g_open_lock);
}

static size_t read_card(int h, const char *path, uint32_t at, uint8_t *dst, size_t n, bool *error) {
    size_t got = 0;
    uint64_t t0 = plat_us();
    while (got < n) {
        int k = plat_read_at(h, dst + got, n - got, (int64_t)at + (int64_t)got);
        if (k < 0) { *error = true; LOGW("file", "reading from the memory card failed (%s)", path ? path : "?"); }
        if (k <= 0) break;
        got += (size_t)k;
    }
    COUNT(reads, 1);
    COUNT(read_us, plat_us() - t0);
    COUNT(read_bytes_kb, (got + 512) >> 10);
    work_end(WORK_FILES, t0, got);
    if (path) work_file(path);
    return got;
}
static size_t from_package(int id, const char *path, uint32_t at, uint8_t *dst, size_t n, bool *error) {
    const size_t had = g_known_files.ahead ? g_known_files.ahead(id, at, dst, n) : 0;
    if (had) { COUNT(ahead_bytes, had); return had; }
    const int h = package_open(id, path);
    if (h < 0) {
        if (g_known_files.open_failed) g_known_files.open_failed(path);
        *error = true;
        return 0;
    }
    const size_t got = read_card(h, path, at, dst, n, error);
    package_done(id, h);
    if (g_known_files.came) g_known_files.came(id, at, dst, got, n);
    return got;
}
// n bytes from the card, or fewer at the end of the file or after an error
static size_t from_card(ReadFile *r, uint32_t at, uint8_t *dst, size_t n) {
    if (r->id >= 0 && r->id < PACKAGES && r->path) return from_package(r->id, r->path, at, dst, n, &r->error);
    if (r->h < 0) {
        pthread_mutex_lock(&g_files_lock);
        if (r->h < 0 && r->path) r->h = card_open(r->path);
        pthread_mutex_unlock(&g_files_lock);
        if (r->h < 0) {
            if (r->path && g_known_files.open_failed) g_known_files.open_failed(r->path);
            r->error = true;
            return 0;
        }
    }
    return read_card(r->h, r->path, at, dst, n, &r->error);
}

// A small piece, through a window
static size_t from_window(ReadFile *r, uint32_t at, uint8_t *dst, size_t n) {
    pthread_mutex_lock(&g_windows_lock);
    Window *w = NULL, *oldest = &g_windows[0];
    for (int i = 0; i < WINDOWS; i++) {
        Window *x = &g_windows[i];
        if (x->of == r) w = x;
        if (!oldest->of) continue;
        if (!x->of || x->used_at < oldest->used_at) oldest = x;
    }
    size_t got = 0;
    if (w && at >= w->at && at < w->at + w->size) {
        got = w->at + w->size - at < n ? w->at + w->size - at : n;
        memcpy(dst, w->data + (at - w->at), got);
        at += (uint32_t)got;
    }
    if (got < n && at < r->size) {
        size_t want = w && at == w->at + w->size ? WINDOW : FIRST;
        if (!w) w = oldest;
        if (want < n - got) want = WINDOW;
        w->of = NULL;
        if (!w->data) w->data = malloc(WINDOW);
        if (w->data) {
            w->at = at;
            w->size = (uint32_t)from_card(r, at, w->data, want);
            w->of = r;
            size_t k = w->size < n - got ? w->size : n - got;
            memcpy(dst + got, w->data, k);
            got += k;
        } else got += from_card(r, at, dst + got, n - got);
    }
    if (w) w->used_at = ++g_window_clock;
    pthread_mutex_unlock(&g_windows_lock);
    return got;
}

// ---- pieces of the packages, in play -----------------------------------------------------------------------------
// While somebody moves about in a town, or people walk, the game reads small pictures all the time: a few KB each, from anywhere in 700
// packages, 5 to 10 ms for every one of them, and the same ones again a little later. So what was read stays here.
// (0.2.9 to 0.3.5 kept whole files of up to 512 KB, 4 MB in all. Where a place needed more packages than went in there, each threw out the
// next one: 330 KB were read for a picture of 5, 5 MB a second, for as long as one stayed.)
enum { PIECE = 16 * 1024, PIECES = 256, AT_ONCE = 16, FEWEST = 12 * AT_ONCE, AHEAD = 4, AT_MOST = 10, ROWS = 1024, SPARE_LEFT = 14 << 20 };
typedef struct { uint8_t *data; uint32_t number, size, used_at; int id; int16_t next; } Piece;             // id -1: empty
static Piece g_piece[PIECES];
static int g_pieces;                             // so many have memory; it comes for AT_ONCE of them together
static int16_t g_row[ROWS];                      // where to look for a piece: 1 + its place, or 0
static uint32_t g_piece_clock;
static pthread_mutex_t g_piece_lock = PTHREAD_MUTEX_INITIALIZER;
static volatile bool g_in_play;
static struct { pthread_mutex_t lock; uint8_t data[AT_MOST * PIECE]; } g_buffer[2] = { { .lock = PTHREAD_MUTEX_INITIALIZER }, { .lock = PTHREAD_MUTEX_INITIALIZER } };       // one for the thread that draws, one for all others

static unsigned row_of(int id, uint32_t number) { return ((uint32_t)id * 2654435761u ^ number * 40503u) % ROWS; }
static int find_piece(int id, uint32_t number) {
    for (int i = g_row[row_of(id, number)]; i; i = g_piece[i - 1].next) if (g_piece[i - 1].id == id && g_piece[i - 1].number == number) return i - 1;
    return -1;
}
static void empty_piece(int k) {
    if (g_piece[k].id < 0) return;
    int16_t *at = &g_row[row_of(g_piece[k].id, g_piece[k].number)];
    while (*at != k + 1) at = &g_piece[*at - 1].next;
    *at = g_piece[k].next;
    g_piece[k].id = -1;
    g_piece[k].used_at = 0;
}
static void more_pieces(void) {                  // as long as nobody else is short of memory
    if (g_pieces + AT_ONCE > PIECES || (g_pieces >= FEWEST && (spare_is_short() || heap_is_full()) && spare_left() < SPARE_LEFT)) return;
    uint8_t *data = heap_take(AT_ONCE * PIECE);
    if (!data) return;
    for (int i = 0; i < AT_ONCE; i++) g_piece[g_pieces++] = (Piece){ .data = data + i * PIECE, .id = -1 };
}
static int place_for_piece(void) {               // an empty one, or the one that was not used for the longest time
    int oldest = -1;
    for (int i = 0; i < g_pieces; i++) if (oldest < 0 || g_piece[i].used_at < g_piece[oldest].used_at) oldest = i;
    if (oldest < 0 || g_piece[oldest].id >= 0) {
        const int had = g_pieces;
        more_pieces();
        if (g_pieces > had) return had;
    }
    if (oldest >= 0) empty_piece(oldest);
    return oldest;
}

void rf_in_play(void) { g_in_play = true; spare_when_empty(rf_give_way); }
void rf_forget(int id) {
    if (id >= 0 && id < PACKAGES) {
        pthread_mutex_lock(&g_open_lock);
        g_changes[id] = true;
        const int k = find_open(id);
        if (k >= 0 && !g_open[k].users) drop_open(k);
        pthread_mutex_unlock(&g_open_lock);
    }
    pthread_mutex_lock(&g_piece_lock);
    for (int i = 0; i < g_pieces; i++) if (g_piece[i].id == id) empty_piece(i);
    pthread_mutex_unlock(&g_piece_lock);
}
bool rf_give_way(void) {                         // (asked by who found no memory, maybe by ourselves: then the lock is taken)
    if (pthread_mutex_trylock(&g_piece_lock)) return false;
    const bool some = g_pieces > 0;
    for (int i = 0; i < g_pieces; i++) empty_piece(i);
    while (g_pieces) { g_pieces -= AT_ONCE; heap_give(g_piece[g_pieces].data); }
    pthread_mutex_unlock(&g_piece_lock);
    return some;
}

static void keep_piece(int id, uint32_t number, const uint8_t *data, uint32_t size) {        // (under the lock)
    const int k = find_piece(id, number) < 0 ? place_for_piece() : -1;
    if (k < 0) return;
    Piece *x = &g_piece[k];
    const unsigned row = row_of(id, number);
    x->id = id;
    x->number = number;
    x->size = size;
    x->used_at = ++g_piece_clock;
    x->next = g_row[row];
    g_row[row] = (int16_t)(k + 1);
    memcpy(x->data, data, size);
}
// n bytes out of the pieces; those that aren't there are read, up to AT_MOST together (a whole picture of 256x256; each time costs 3 ms): as many as are wanted, or AHEAD when the reading
// goes on where the last piece ended. false: from the card then.
// (While one thread waits for the card, the others find what is there: the lock is only held to copy)
static bool from_pieces(int id, const char *path, uint32_t whole, uint32_t at, uint8_t *dst, size_t n) {
    if (!g_in_play || id < 0 || id >= PACKAGES || !path || n > 16 * PIECE || !n || at >= whole || n > whole - at) return false;
    if (g_known_files.in_one_go && g_known_files.in_one_go()) return false;  // (a whole town is loaded: as in the first loading then)
    const uint32_t last = (at + (uint32_t)n - 1) / PIECE, end = (whole - 1) / PIECE;
    bool ok = !g_changes[id];
    for (uint32_t p = at / PIECE; ok && p <= last; ) {
        const uint32_t begin = p * PIECE, a = at > begin ? at - begin : 0;
        pthread_mutex_lock(&g_piece_lock);
        const int k = find_piece(id, p);
        if (k >= 0) {
            Piece *x = &g_piece[k];
            const uint32_t b = at + (uint32_t)n - begin < x->size ? at + (uint32_t)n - begin : x->size;
            x->used_at = ++g_piece_clock;
            memcpy(dst + (begin + a - at), x->data + a, b - a);
            pthread_mutex_unlock(&g_piece_lock);
            p++;
            continue;
        }
        uint32_t most = last - p + 1, count = 1;
        if (most < AHEAD && p && find_piece(id, p - 1) >= 0) most = AHEAD;
        while (count < most && count < AT_MOST && p + count <= end && find_piece(id, p + count) < 0) count++;
        pthread_mutex_unlock(&g_piece_lock);
        const uint32_t size = whole - begin < count * PIECE ? whole - begin : count * PIECE;
        const int mine = work_is_main_thread() ? 0 : 1;
        uint8_t *data = g_buffer[mine].data;
        pthread_mutex_lock(&g_buffer[mine].lock);
        bool kept = !mine && g_known_files.piece != NULL;
        for (uint32_t i = 0; kept && i < count; i++) kept = g_known_files.piece(id, p + i, data + i * PIECE, size - i * PIECE < PIECE ? size - i * PIECE : PIECE);
        ok = kept || from_package(id, path, begin, data, size, &(bool){ false }) == size;
        for (uint32_t i = 0; ok && !kept && !mine && g_known_files.piece_was_read && i < count; i++)
            g_known_files.piece_was_read(id, p + i, data + i * PIECE, size - i * PIECE < PIECE ? size - i * PIECE : PIECE);
        if (ok) {
            pthread_mutex_lock(&g_piece_lock);
            for (uint32_t i = count; i-- > 0; ) keep_piece(id, p + i, data + i * PIECE, size - i * PIECE < PIECE ? size - i * PIECE : PIECE);          // (the first one last: it is the one that is used now)
            pthread_mutex_unlock(&g_piece_lock);
            const uint32_t b = at + (uint32_t)n - begin < size ? at + (uint32_t)n - begin : size;
            memcpy(dst + (begin + a - at), data + a, b - a);
            p += count;
        }
        pthread_mutex_unlock(&g_buffer[mine].lock);
    }
    return ok;
}

bool rf_package(const FILE *f, RfPackage *p) {
    if (!f || !rf_is(f) || rf(f)->id < 0 || rf(f)->id >= PACKAGES || !rf(f)->path || rf(f)->memory) return false;
    p->id = rf(f)->id;
    p->size = rf(f)->size;
    return (size_t)snprintf(p->path, sizeof p->path, "%s", rf(f)->path) < sizeof p->path;
}
bool rf_read_package(const RfPackage *p, uint32_t at, void *to, size_t n, bool keep) {
    if (at > p->size || n > p->size - at) return false;
    if (g_known_files.ready && g_known_files.ready(p->id, at, to, n)) { COUNT(ready_bytes, n); return true; }
    return (keep && from_pieces(p->id, p->path, p->size, at, to, n)) || from_package(p->id, p->path, at, to, n, &(bool){ false }) == n;
}

size_t rf_read(FILE *f, void *to, size_t n) {
    ReadFile *r = rf(f);
    uint8_t *dst = to;
    size_t done = 0;
    if (n && r->pushed >= 0) { dst[done++] = (uint8_t)r->pushed; r->pushed = -1; r->at++; }
    size_t left = r->at < r->size ? r->size - r->at : 0, want = n - done;
    if (want > left) { want = left; r->eof = true; }
    if (!want) return done;
    size_t got;
    if (r->memory) { memcpy(dst + done, r->memory + r->at, want); got = want; }
    else if (r->id >= 0 && g_known_files.ready && g_known_files.ready(r->id, r->at, dst + done, want)) { COUNT(ready_bytes, want); got = want; }
    else if (from_pieces(r->id, r->path, r->size, r->at, dst + done, want)) got = want;
    else {
        got = want >= BIG ? from_card(r, r->at, dst + done, want) : from_window(r, r->at, dst + done, want);
        if (got && r->id >= 0 && g_known_files.was_read) g_known_files.was_read(r->id, r->at, dst + done, got);
    }
    r->at += (uint32_t)got;
    return done + got;
}

int rf_getc(FILE *f) { uint8_t c; return rf_read(f, &c, 1) == 1 ? c : EOF; }
int rf_ungetc(int c, FILE *f) {
    ReadFile *r = rf(f);
    if (c == EOF || r->pushed >= 0 || !r->at) return EOF;
    r->pushed = c & 0xff;
    r->at--;
    r->eof = false;
    return r->pushed;
}
char *rf_gets(FILE *f, char *s, int n) {
    int k = 0;
    while (k < n - 1) {
        int c = rf_getc(f);
        if (c == EOF) break;
        s[k++] = (char)c;
        if (c == '\n') break;
    }
    if (!k) return NULL;
    s[k] = 0;
    return s;
}

int rf_seek(FILE *f, long off, int whence) {
    ReadFile *r = rf(f);
    int64_t to = off + (whence == SEEK_SET ? 0 : whence == SEEK_CUR ? (int64_t)r->at : (int64_t)r->size);
    if (to < 0 || to > INT32_MAX) return -1;
    r->at = (uint32_t)to;
    r->pushed = -1;
    r->eof = false;
    return 0;
}
long rf_tell(FILE *f) { return (long)rf(f)->at; }
bool rf_eof(FILE *f) { return rf(f)->eof; }
bool rf_error(FILE *f) { return rf(f)->error; }
void rf_clear(FILE *f) { rf(f)->eof = rf(f)->error = false; }

CardTime rf_card_time(void) {
    return (CardTime){ .opens = g_card.opens, .reads = g_card.reads, .open_ms = g_card.open_us / 1000, .read_ms = g_card.read_us / 1000,
                       .read_kb = g_card.read_bytes_kb, .ready_kb = g_card.ready_bytes >> 10, .ahead_kb = g_card.ahead_bytes >> 10 };
}
