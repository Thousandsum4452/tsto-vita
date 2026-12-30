// The pictures of the town side by side in one file.
//
// The biggest town shows 2,850 different buildings, and as many steps of people and animals again: 60 MB of small files, packed, in 320 packages. On a Vita each of
// them took 20 to 30 ms: 10 to find the package (the console keeps only some of them open), the rest to read 10 KB. Whoever moved over the map was faster
// than that, so buildings popped up late, everywhere.
//
// So every picture that is read goes into <data>/app/album.bin as well, as it is in its package. While nothing else is to be done, a thread also puts in those of
// the buildings nobody has looked at yet, in the order in which they stand on the map (game/around.c). So what is needed together lies together: one
// reading of a page of 128 KB takes 14 ms and brings a dozen pictures from the same street. The pages around the view are in memory before anybody goes there.
//
// album.idx says what is where. It is written after the pictures, so a start that was cut off costs the last page at most. Every picture has a checksum; one
// that is damaged comes from its package. The two belong to one set of packages (the number in the head); with another they are made anew.
#include "album.h"
#include "../android/bionic.h"
#include "../android/spare.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include "../../libs/libdeflate/libdeflate.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

#define MAGIC "TSTOalb1"
enum {
    MOST = 24000, ROWS = 1 << 15,                // pictures; places to look for one
    SLOTS = 120, AT_ONCE = 24, FEWEST = 24,      // pages in memory: 15 MB at most, 3 MB more at a time (what a save wants in one piece, should it come to that); 3 MB even when memory is short
    SPARE_MB = 28, SPARE_LEAST_MB = 16,          // so much has to be left over for more than the fewest once the heap was full; with less they are given back
    HEAP_MORE_MB = 24, HEAP_LEAST_MB = 12,       // the same for what the heap itself has free. (While a town opens it is full; later 30 to 40 MB of it are empty)
    CARD_MB = 300,                               // so much stays free on the memory card
};
typedef struct { char magic[8]; uint32_t content, unused; } Head;
typedef struct { uint8_t *data; int page; bool in_heap; } Slot;              // page -1: empty; in_heap: taken from what the heap had free

static AlbumPicture *g_picture;
static int g_pictures, g_room, g_pages;          // g_pages: whole ones in the file; the next one is being filled
static uint16_t g_row[ROWS];                     // 1 + its number, or 0; the next place when somebody else is there
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;                   // of these four
static int g_file = -1, g_index = -1;
static bool g_on, g_full;

static Slot g_slot[SLOTS];
static int g_slots;
static uint8_t g_slot_of[ALBUM_PAGES];           // 1 + where a page is, or 0
static uint32_t g_used[ALBUM_PAGES], g_clock;
static pthread_mutex_t g_slots_lock = PTHREAD_MUTEX_INITIALIZER;             // held as long as somebody reads from them
static struct { int slot; uint32_t used; int first; } g_new = { .slot = -1 };                                  // the page that is being filled: its pictures begin at `first`
static struct { unsigned fetched, read; uint64_t us; } g_count;

uint64_t album_name(const char *a, const char *b) {
    uint64_t h = 14695981039346656037u;
    for (; a && *a; a++) h = (h ^ (uint8_t)*a) * 1099511628211u;
    for (; b && *b; b++) h = (h ^ (uint8_t)*b) * 1099511628211u;
    return h;
}

// ---- which pictures there are (under the lock) -----------------------------------------------------------------------------------
static uint32_t row_of(uint64_t name) { return (uint32_t)(name ^ name >> 32) % ROWS; }
static int find(uint64_t name) {
    for (uint32_t r = row_of(name); g_row[r]; r = (r + 1) % ROWS) if (g_picture[g_row[r] - 1].name == name) return g_row[r] - 1;
    return -1;
}
static bool put(const AlbumPicture *p) {
    if (g_pictures == g_room) {
        AlbumPicture *more = g_room < MOST ? realloc(g_picture, (size_t)(g_room + 2000) * sizeof *more) : NULL;
        if (!more) return false;
        g_picture = more;
        g_room += 2000;
    }
    uint32_t r = row_of(p->name);
    while (g_row[r]) r = (r + 1) % ROWS;
    g_picture[g_pictures++] = *p;
    g_row[r] = (uint16_t)g_pictures;
    return true;
}
int album_find(uint64_t name) {
    pthread_mutex_lock(&g_lock);
    const int i = g_pictures ? find(name) : -1;
    pthread_mutex_unlock(&g_lock);
    return i;
}
AlbumPicture album_picture(int i) {
    pthread_mutex_lock(&g_lock);
    const AlbumPicture p = i >= 0 && i < g_pictures ? g_picture[i] : (AlbumPicture){ 0 };
    pthread_mutex_unlock(&g_lock);
    return p;
}

// ---- the two files -------------------------------------------------------------------------------------------------------------
static void path_of(char *out, size_t n, const char *name) { snprintf(out, n, "%s/app/%s", plat_data_dir(), name); }
static bool write_all(int h, const void *data, size_t n) {
    for (size_t done = 0; done < n; ) {
        const int k = plat_write(h, (const char *)data + done, n - done);
        if (k <= 0) return false;
        done += (size_t)k;
    }
    return true;
}
static bool read_all(int h, void *data, size_t n, int64_t at) {
    for (size_t done = 0; done < n; ) {
        const int k = plat_read_at(h, (char *)data + done, n - done, at + (int64_t)done);
        if (k <= 0) return false;
        done += (size_t)k;
    }
    return true;
}
static bool load(uint32_t content) {
    char file[300], index[300];
    path_of(file, sizeof file, "album.bin");
    path_of(index, sizeof index, "album.idx");
    g_file = plat_open_more(file);
    g_index = plat_open_more(index);
    if (g_file < 0 || g_index < 0) return false;
    const int64_t size = plat_size(g_index), whole = plat_size(g_file) / ALBUM_PAGE;
    Head head = { .content = 0 };
    if (size < (int64_t)sizeof head || !read_all(g_index, &head, sizeof head, 0) || memcmp(head.magic, MAGIC, sizeof head.magic) || head.content != content) return false;
    const int n = (int)((size - (int64_t)sizeof head) / (int64_t)sizeof(AlbumPicture));
    AlbumPicture *all = n > 0 && n <= MOST ? malloc((size_t)n * sizeof *all) : NULL;
    if (n && (!all || !read_all(g_index, all, (size_t)n * sizeof *all, sizeof head))) { free(all); return false; }
    for (int i = 0; i < n; i++) {
        const AlbumPicture *p = &all[i];
        const int page = (int)(p->at / ALBUM_PAGE);
        if (page >= whole || page >= ALBUM_PAGES || !p->packed || p->packed > ALBUM_PAGE || p->at % ALBUM_PAGE > ALBUM_PAGE - p->packed || find(p->name) >= 0 || !put(p)) continue;
        if (page >= g_pages) g_pages = page + 1;
    }
    free(all);
    // The next one goes to the end of what is known (after a start that was cut off there may be half a picture more)
    return plat_seek(g_file, (int64_t)g_pages * ALBUM_PAGE) && plat_seek(g_index, (int64_t)sizeof head + (int64_t)n * (int64_t)sizeof(AlbumPicture));
}
static bool begin(uint32_t content) {
    char file[300], index[300];
    path_of(file, sizeof file, "album.bin");
    path_of(index, sizeof index, "album.idx");
    if (g_file >= 0) plat_close(g_file);
    if (g_index >= 0) plat_close(g_index);
    g_pictures = g_pages = 0;
    memset(g_row, 0, sizeof g_row);
    int h = plat_open(index, true);              // (both are empty now)
    if (h >= 0) plat_close(h);
    h = plat_open(file, true);
    if (h >= 0) plat_close(h);
    g_index = plat_open_more(index);
    g_file = plat_open_more(file);
    Head head = { .content = content };
    memcpy(head.magic, MAGIC, sizeof head.magic);
    return g_file >= 0 && g_index >= 0 && write_all(g_index, &head, sizeof head);
}

// ---- pages in memory (under their lock) --------------------------------------------------------------------------------------------
bool album_has(int page) { return page >= 0 && page < ALBUM_PAGES && __atomic_load_n(&g_slot_of[page], __ATOMIC_RELAXED); }
void album_use(int page) { if (page >= 0 && page < ALBUM_PAGES) __atomic_store_n(&g_used[page], __atomic_add_fetch(&g_clock, 1, __ATOMIC_RELAXED), __ATOMIC_RELAXED); }
static void empty(int s) {
    if (g_slot[s].page >= 0) __atomic_store_n(&g_slot_of[g_slot[s].page], 0, __ATOMIC_RELAXED);
    g_slot[s].page = -1;
}
static bool g_rests;
static bool is_scarce(void) { return heap_is_full() || spare_is_short(); }
static bool may_grow(void) {
    return !__atomic_load_n(&g_rests, __ATOMIC_RELAXED) && g_slots < SLOTS && (g_slots < FEWEST || !is_scarce() || spare_left() >= (size_t)SPARE_MB << 20 || heap_left() >= (size_t)HEAP_MORE_MB << 20);
}
static bool is_needed_elsewhere(void) {          // where one of those over the fewest lies, memory has run low since
    if (g_slots <= FEWEST || !is_scarce()) return false;
    bool heap = false, spare = false;
    for (int i = FEWEST; i < g_slots; i += AT_ONCE) { heap |= g_slot[i].in_heap; spare |= !g_slot[i].in_heap; }
    return (spare && spare_left() < (size_t)SPARE_LEAST_MB << 20) || (heap && heap_left() < (size_t)HEAP_LEAST_MB << 20);
}
static void new_page_to_front(void) {            // (or it would hold on to all the others, wherever it is)
    if (g_new.slot < AT_ONCE) return;
    empty(0);
    memcpy(g_slot[0].data, g_slot[g_new.slot].data, ALBUM_PAGE);
    g_slot[0].page = g_slot[g_new.slot].page;
    g_slot[g_new.slot].page = -1;
    __atomic_store_n(&g_slot_of[g_slot[0].page], 1, __ATOMIC_RELAXED);
    g_new.slot = 0;
}
static bool give_slots(int most) {               // until so many are left; the first ones stay as long as a page is being filled there
    bool some = false;
    if (g_slots > most) new_page_to_front();
    while (g_slots > most && !(g_new.slot >= g_slots - AT_ONCE)) {
        for (int i = 0; i < AT_ONCE; i++) empty(--g_slots);
        heap_give(g_slot[g_slots].data);
        some = true;
    }
    return some;
}
int album_room(void) {                           // (asked every few frames: so it is also when what is needed elsewhere goes back)
    if (is_needed_elsewhere() && !pthread_mutex_trylock(&g_slots_lock)) {
        give_slots(FEWEST);
        pthread_mutex_unlock(&g_slots_lock);
    }
    return g_slots + (may_grow() ? AT_ONCE : 0) - 2;                          // (one is being filled)
}
static void more_slots(void) {
    if (!may_grow()) return;
    const size_t size = (size_t)AT_ONCE * ALBUM_PAGE;
    // Beside the heap, as long as nobody needs that. Once the heap has been full, what the processor reads fast is the game's: a page is only read when one of its pictures
    // is wanted, but how everybody moves is in every turn of the town. (Up to 0.4.5 the pages had 15 MB of it, and the game's own things were in the slow memory.)
    // And what the heap has free inside, once everything is there, is as good as any
    const bool in_heap = g_slots >= FEWEST && is_scarce() && heap_left() >= (size_t)HEAP_MORE_MB << 20;
    uint8_t *data = in_heap ? heap_take_spare(size) : heap_is_full() && g_slots >= FEWEST ? spare_take_slow(size) : spare_take_fast(size, 16);
    if (!data && in_heap) return;
    if (!data) data = g_slots < FEWEST || !heap_is_full() ? heap_take_to_keep(size) : heap_take_spare(size);
    if (!data) return;
    for (int i = 0; i < AT_ONCE; i++) g_slot[g_slots++] = (Slot){ data + i * ALBUM_PAGE, -1, in_heap };
}
static int slot_for(int page) {                  // an empty one, or the one that was not used for the longest time
    int oldest = -1;
    static bool moved;                           // (out of the game's way, see above)
    if (heap_is_full() && !moved) { give_slots(FEWEST); moved = g_slots <= FEWEST; }
    if (is_needed_elsewhere()) give_slots(FEWEST);
    for (int round = 0; round < 2; round++) {
        for (int i = 0; i < g_slots; i++) {
            if (i == g_new.slot) continue;
            if (g_slot[i].page < 0) { oldest = i; break; }
            if (oldest < 0 || g_used[g_slot[i].page] < g_used[g_slot[oldest].page]) oldest = i;
        }
        if (round || (oldest >= 0 && g_slot[oldest].page < 0)) break;
        more_slots();
    }
    if (oldest < 0) return -1;
    empty(oldest);
    g_slot[oldest].page = page;
    return oldest;
}
static bool give_way(void) {                     // (asked by who found no memory, maybe by ourselves: then the lock is taken)
    if (pthread_mutex_trylock(&g_slots_lock)) return false;
    const bool some = give_slots(g_slots > FEWEST && !g_rests ? FEWEST : 0);                                // (whoever asks once more needs the last ones, too)
    pthread_mutex_unlock(&g_slots_lock);
    return some;
}
void album_rest(bool on) {
    if (on == __atomic_exchange_n(&g_rests, on, __ATOMIC_RELAXED) || !on) return;
    pthread_mutex_lock(&g_slots_lock);
    give_slots(0);
    pthread_mutex_unlock(&g_slots_lock);
}
static bool read_page(int page, uint8_t *to) {
    if (read_all(g_file, to, ALBUM_PAGE, (int64_t)page * ALBUM_PAGE)) return true;
    char file[300];                              // (after a standby the console may have closed it)
    path_of(file, sizeof file, "album.bin");
    const int again = plat_open_more(file);
    if (again < 0) return false;
    plat_close(g_file);
    g_file = again;
    return plat_seek(g_file, (int64_t)g_pages * ALBUM_PAGE) && read_all(g_file, to, ALBUM_PAGE, (int64_t)page * ALBUM_PAGE);
}
static bool fetch(int page) {
    if (album_has(page)) return true;
    if (page < 0 || page >= g_pages) return false;
    const int s = slot_for(page);
    if (s < 0) return false;
    const uint64_t begun = plat_us();
    if (!read_page(page, g_slot[s].data)) { g_slot[s].page = -1; return false; }
    g_count.fetched++;
    g_count.us += plat_us() - begun;
    __atomic_store_n(&g_slot_of[page], (uint8_t)(s + 1), __ATOMIC_RELAXED);
    return true;
}
bool album_fetch(int page) {
    pthread_mutex_lock(&g_slots_lock);
    const bool ok = fetch(page);
    pthread_mutex_unlock(&g_slots_lock);
    return ok;
}
bool album_read(int i, void *to) {
    static struct libdeflate_decompressor *d;
    const AlbumPicture p = album_picture(i);
    const int page = (int)(p.at / ALBUM_PAGE);
    if (!p.packed) return false;
    album_use(page);
    pthread_mutex_lock(&g_slots_lock);
    if (!d) d = libdeflate_alloc_decompressor();
    const uint8_t *from = d && fetch(page) ? g_slot[g_slot_of[page] - 1].data + p.at % ALBUM_PAGE : NULL;
    const bool ok = from && crc32(0, from, p.packed) == p.crc && libdeflate_deflate_decompress(d, from, p.packed, to, p.size, NULL) == LIBDEFLATE_SUCCESS;
    pthread_mutex_unlock(&g_slots_lock);
    g_count.read += ok;
    return ok;
}

static void no_more_when_full(void) {
    uint64_t total = 0, left = 0;
    if (plat_disk_space(plat_data_dir(), &total, &left) && left < (uint64_t)CARD_MB << 20) g_full = true;
}

// ---- new ones ----------------------------------------------------------------------------------------------------------------------
static void write_page(void) {
    enum { LOOK_EVERY = 64 };                    // pages: 8 MB
    if (g_new.slot < 0 || !g_new.used) return;
    if (g_pages % LOOK_EVERY == LOOK_EVERY - 1) no_more_when_full();
    pthread_mutex_lock(&g_slots_lock);
    uint8_t *data = g_slot[g_new.slot].data;
    memset(data + g_new.used, 0, ALBUM_PAGE - g_new.used);
    const int n = g_pictures - g_new.first;
    const bool ok = write_all(g_file, data, ALBUM_PAGE) && write_all(g_index, &g_picture[g_new.first], (size_t)n * sizeof *g_picture);
    if (!ok) {                                   // the card is full, or gone. What is in memory can still be used, but nothing comes after it
        LOGW("album", "cannot write to the pictures' file (memory card full?)");
        g_full = true;
    }
    g_pages++;
    g_new.slot = -1;                             // (an ordinary page from now on)
    pthread_mutex_unlock(&g_slots_lock);
}
// (A page that is nearly empty isn't worth its place: what is in it comes from its package the next time)
void album_write(void) { if (g_new.used >= ALBUM_PAGE / 2) write_page(); }
bool album_add(uint64_t name, const void *packed, uint32_t packed_size, uint32_t size, int w, int h) {
    if (!g_on || g_full || !packed_size || packed_size > ALBUM_PAGE || album_find(name) >= 0) return false;
    if (g_new.slot >= 0 && g_new.used + packed_size > ALBUM_PAGE) write_page();
    if (g_full || (g_new.slot < 0 && g_pages >= ALBUM_PAGES)) return false;
    pthread_mutex_lock(&g_slots_lock);
    if (g_new.slot < 0) {
        const int s = slot_for(g_pages);
        if (s >= 0) {
            g_new.slot = s;
            g_new.used = 0;
            g_new.first = g_pictures;
            album_use(g_pages);
            __atomic_store_n(&g_slot_of[g_pages], (uint8_t)(s + 1), __ATOMIC_RELAXED);
        }
    }
    bool ok = g_new.slot >= 0;
    if (ok) {
        const AlbumPicture p = { .name = name, .at = (uint32_t)g_pages * ALBUM_PAGE + g_new.used, .packed = packed_size, .size = size, .w = (uint16_t)w, .h = (uint16_t)h,
                                 .crc = (uint32_t)crc32(0, packed, packed_size) };
        memcpy(g_slot[g_new.slot].data + g_new.used, packed, packed_size);
        pthread_mutex_lock(&g_lock);
        ok = put(&p);
        pthread_mutex_unlock(&g_lock);
        if (ok) g_new.used += (packed_size + 15) & ~15u;
        if (g_new.used > ALBUM_PAGE) g_new.used = ALBUM_PAGE;
    }
    pthread_mutex_unlock(&g_slots_lock);
    return ok;
}

// ---- pieces of packages --------------------------------------------------------------------------------------------------------------
// The first time the store opens the game reads 27 of them from as many places, a third of a second. They are written down as they come, and the thread puts them in
typedef struct Kept { struct Kept *next; uint64_t name; uint32_t size; uint8_t data[]; } Kept;
enum { WAITING = 48 };
static Kept *g_kept, **g_kept_end = &g_kept;
static int g_kept_n;
static pthread_mutex_t g_kept_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t piece_name(int package, uint32_t number) {
    char a[48];
    snprintf(a, sizeof a, "piece %u of package %d", (unsigned)number, package);
    return album_name(a, NULL);
}
bool album_piece(int package, uint32_t number, void *to, size_t n) {
    const int i = g_on ? album_find(piece_name(package, number)) : -1;
    return i >= 0 && album_picture(i).size == n && album_read(i, to);
}
void album_keep_piece(int package, uint32_t number, const void *data, size_t n) {
    if (!g_on || g_full || __atomic_load_n(&g_kept_n, __ATOMIC_RELAXED) >= WAITING) return;
    Kept *k = heap_take_to_keep(sizeof *k + n);
    if (!k) return;
    *k = (Kept){ .name = piece_name(package, number), .size = (uint32_t)n };
    memcpy(k->data, data, n);
    pthread_mutex_lock(&g_kept_lock);
    *g_kept_end = k;
    g_kept_end = &k->next;
    __atomic_add_fetch(&g_kept_n, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&g_kept_lock);
}
static size_t deflated(void *to, size_t room, const void *from, size_t n) {
    z_stream z = { .next_in = (Bytef *)(uintptr_t)from, .avail_in = (uInt)n, .next_out = to, .avail_out = (uInt)room };
    if (deflateInit2(&z, 1, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return 0;
    const bool ok = deflate(&z, Z_FINISH) == Z_STREAM_END;
    deflateEnd(&z);
    return ok ? z.total_out : 0;
}
bool album_put_pieces(void) {
    pthread_mutex_lock(&g_kept_lock);
    Kept *all = g_kept;
    g_kept = NULL;
    g_kept_end = &g_kept;
    __atomic_store_n(&g_kept_n, 0, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&g_kept_lock);
    if (!all) return false;
    for (Kept *k = all, *next; k; k = next) {
        next = k->next;
        const size_t room = k->size + k->size / 100 + 100;                   // (most of it is packed already)
        uint8_t *packed = heap_take(room);
        const size_t n = packed ? deflated(packed, room, k->data, k->size) : 0;
        if (n) album_add(k->name, packed, (uint32_t)n, k->size, 0, 0);
        heap_give(packed);
        heap_give(k);
    }
    return true;
}

void album_start(uint32_t content) {
    if (g_on) return;
    const uint64_t begun = plat_us();
    for (int i = 0; i < SLOTS; i++) g_slot[i].page = -1;
    g_on = load(content) || begin(content);
    if (!g_on) { LOGW("album", "no file for the town's pictures: they come from their packages, one by one"); return; }
    no_more_when_full();
    spare_when_empty(give_way);
    LOGI("album", "%d pictures are side by side in %d pages (looked up in %u ms)%s", g_pictures, g_pages, (unsigned)((plat_us() - begun) / 1000), g_full ? "; no more are added: the memory card is nearly full" : "");
}
AlbumCount album_count(void) {
    AlbumCount c = { .pictures = g_pictures, .pages = g_pages, .room = g_slots, .fetched = g_count.fetched, .ms = (unsigned)(g_count.us / 1000), .read = g_count.read };
    for (int i = 0; i < g_slots; i++) c.in_memory += g_slot[i].page >= 0;
    g_count.fetched = g_count.read = 0;
    g_count.us = 0;
    return c;
}
