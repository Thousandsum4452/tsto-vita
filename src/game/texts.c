// The game's texts, found without reading through the whole text file each time.
//
// All texts of a language are in one package, in some ten packed files (one for buildings, one for quests, ...). Such a
// file is a row of sections: a name ("qst_allthemayorsfunds_"), the number of texts, and the texts with their keys:
//     "SBTP" 1 0, then for each section:  u8 length, name, u32 count, count x (u8 length, key, u32 length, text)
// (numbers with the high byte first). To find one text the game (libscorpio 0x133c744) starts at the first section and
// reads on until the right one comes. The file with the quests is 8 MB, and packed, so each time it is unpacked from its
// start; it happens some 140 times on the way to the town, 750 MB unpacked for 10 MB of texts: over a minute on the Vita,
// and a hitch whenever a quest speaks later on.
//
// So here a text file is unpacked once and stays in memory with a list of its sections. The game's own function
// still does the work, but the file it gets to read is a small one, made up of the section it looks for.
//
// In a very big town memory is short. The quests' file is packed again then, in blocks of whole sections: 8 MB
// become some 3, and a look-up unpacks one block of 64 KB.
#include "texts.h"
#include "../android/bionic.h"
#include "../content/pack.h"
#include "../server/town.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The game's string: the characters are elsewhere, or right after the first word when they are few
typedef struct { const char *text; union { const char *end; struct { uint8_t length; char here[7]; }; }; } GameString;
static size_t length_of(const GameString *s) { return s->text == s->here ? s->length : (size_t)(s->end - s->text); }

// The game's file objects, as far as they are used here
enum { DO_READ = 2, DO_AT_END = 17, DO_SEEK = 19, DO_COUNT = 40 };                   // places in their table of functions
typedef struct { uintptr_t *functions; } GameFile;
typedef struct { uint32_t name[2], offset; uint16_t packed, unused; uint32_t crc, packed_size, size; } ZipEntry;
typedef struct { uintptr_t *functions; uint32_t a[24]; const ZipEntry *entry; } PackedFile;       // a file in a package (0x12eb5b0)
_Static_assert(offsetof(PackedFile, entry) == 100 && offsetof(ZipEntry, size) == 24, "the game's layout");

#define FIND_TEXT 0x133c744u
#define PACKED_READ 0x12eb878u
#define PACKED_SEEK 0x12ebb3cu
static const uint32_t g_find_code[4] = { 0xe92d4ff0u /* push {r4-fp, lr} */, 0xe28db01cu /* add fp, sp, #28 */,
                                         0xe24dd0d4u /* sub sp, sp, #212 */, 0xe24dda01u /* sub sp, sp, #4096 */ };
typedef void *(*FindText)(void *pool, void *file, const GameString *section, const GameString *key, int what);
static FindText g_find;                          // the game's own function
static uintptr_t g_base;

// ---- a text file in memory --------------------------------------------------------------------------------------------
typedef struct { uint32_t name, count, first, end; uint8_t length; } Section;       // places in the file
typedef struct { uint32_t at, size, packed; uint8_t *data; } Block;                  // at: place in the file. packed 0: it isn't
typedef struct { uint32_t crc, size; uint8_t *data; Section *sections; int n; Block *blocks; int nblocks; uint8_t *names; int users; } TextFile;        // data or blocks, names; users: so many read in it just now
enum { MOST_FILES = 24 };
static TextFile g_files[MOST_FILES];
static int g_nfiles;
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;

static uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }

// Goes over a text at `at`; 0: the file ends before it does
static uint32_t skip_text(const uint8_t *d, uint32_t size, uint32_t at) {
    if (at >= size || size - at < 5u + d[at]) return 0;
    at += 1u + d[at];
    uint32_t n = be32(d + at);
    at += 4;
    return n <= size - at ? at + n : 0;
}

static bool list_sections(TextFile *t) {
    const uint8_t *d = t->data;
    int room = 0;
    if (t->size < 6 || memcmp(d, "SBTP\1", 6)) return false;
    for (uint32_t at = 6; at < t->size;) {
        if (t->size - at < 5u + d[at]) return false;
        Section s = { .name = at + 1, .length = d[at] };
        s.count = be32(d + at + 1 + d[at]);
        s.first = at + 5 + d[at];
        at = s.first;
        for (uint32_t i = 0; i < s.count; i++) if (!(at = skip_text(d, t->size, at))) return false;
        s.end = at;
        if (t->n == room) {
            Section *more = realloc(t->sections, (size_t)(room = room ? room * 2 : 64) * sizeof *more);
            if (!more) return false;
            t->sections = more;
        }
        t->sections[t->n++] = s;
    }
    return true;
}

// Instead of its data: blocks, each packed, and the names of the sections. The places in the file stay as they are.
// A thread of its own does it, 2 s on a Vita; until it is done the texts are read as they were
static void *pack_text(void *file) {
    TextFile *t = file;
    plat_thread_is(THREAD_HELPS);
    enum { BLOCK = 64 << 10 };
    const uint64_t t0 = plat_ms();
    size_t letters = 0, kept = 0, most = 0;
    int n = 0;
    for (int i = 0; i < t->n; i++) letters += t->sections[i].length;
    Block *b = calloc(t->size / (BLOCK / 2) + 2, sizeof *b);
    uint8_t *names = malloc(letters + 1), *room = NULL;
    bool ok = b && names;
    for (int i = 0; ok && i < t->n;) {
        const int first = i;
        const uint32_t at = t->sections[i].first;
        while (i < t->n && (i == first || t->sections[i].end - at <= BLOCK)) i++;
        const uint32_t size = t->sections[i - 1].end - at;
        if ((ok = n < (int)(t->size / (BLOCK / 2) + 2)) && size > most) { free(room); room = malloc(size); most = size; ok = room != NULL; }
        if (!ok) break;
        const size_t packed = pack(room, size, t->data + at, size), takes = packed ? packed : size;
        b[n] = (Block){ at, size, (uint32_t)packed, malloc(takes + 1) };
        if (!(ok = b[n].data != NULL)) break;
        memcpy(b[n++].data, packed ? room : t->data + at, takes);
        kept += takes;
    }
    free(room);
    if (!ok) { for (int i = 0; b && i < n; i++) free(b[i].data); free(b); free(names); return NULL; }
    pthread_mutex_lock(&g_lock);
    while (t->users) { pthread_mutex_unlock(&g_lock); plat_sleep_ms(1); pthread_mutex_lock(&g_lock); }
    uint32_t to = 0;
    for (int i = 0; i < t->n; i++) { memcpy(names + to, t->data + t->sections[i].name, t->sections[i].length); t->sections[i].name = to; to += t->sections[i].length; }
    free(t->data);
    t->data = NULL;
    t->blocks = b;
    t->nblocks = n;
    t->names = names;
    pthread_mutex_unlock(&g_lock);
    LOGI("text", "%u KB of texts packed to %u KB in %u ms: memory is short in a big town", (unsigned)(t->size >> 10), (unsigned)(kept >> 10), (unsigned)(plat_ms() - t0));
    return NULL;
}
static void pack_beside(TextFile *t) {
    pthread_t thread;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 32 << 10);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&thread, &a, pack_text, t)) LOGW("text", "no thread to pack the texts: they stay as they are");
    pthread_attr_destroy(&a);
}
// The texts of a section, up to where they start; NULL: no memory. *own: to be freed
static const uint8_t *texts_of(const TextFile *t, const Section *s, uint8_t **own) {
    *own = NULL;
    if (t->data) return t->data;
    int lo = 0, hi = t->nblocks - 1;
    while (lo < hi) { const int mid = (lo + hi + 1) / 2; if (t->blocks[mid].at <= s->first) lo = mid; else hi = mid - 1; }
    const Block *b = &t->blocks[lo];
    if (!b->packed) return b->data - b->at;
    *own = heap_take(b->size);
    if (!*own || !pack_open(*own, b->size, b->data, b->packed)) { LOGE("text", "a block of texts can't be unpacked"); heap_give(*own); *own = NULL; return NULL; }
    return *own - b->at;
}

// The game's packed file as a TextFile; NULL: it isn't one, or there is no memory for it
static TextFile *text_file(PackedFile *f) {
    if (f->functions[DO_READ] != g_base + PACKED_READ || f->functions[DO_SEEK] != g_base + PACKED_SEEK || !f->entry) return NULL;
    uint32_t crc = f->entry->crc, size = f->entry->size;
    for (int i = 0; i < g_nfiles; i++)
        if (g_files[i].crc == crc && g_files[i].size == size) return g_files[i].sections ? &g_files[i] : NULL;
    if (g_nfiles == MOST_FILES || !size || size > (24u << 20)) return NULL;
    TextFile *t = &g_files[g_nfiles];
    *t = (TextFile){ .crc = crc, .size = size, .data = malloc((size_t)size + 1) };
    if (!t->data) return NULL;
    uint64_t t0 = plat_ms();
    ((void (*)(void *, uint32_t))f->functions[DO_SEEK])(f, 0);
    uint32_t got = ((uint32_t (*)(void *, void *, uint32_t))f->functions[DO_READ])(f, t->data, size);
    g_nfiles++;                                  // (also when it is no good: not to try again)
    if (got != size || !list_sections(t)) {
        LOGW("text", "a text file of %u bytes is not as expected: the game reads it itself", (unsigned)size);
        free(t->data);
        free(t->sections);
        t->data = NULL;
        t->sections = NULL;
        return NULL;
    }
    LOGI("text", "a text file of %u KB with %d sections, from \"%.*s\" on, unpacked in %u ms", (unsigned)(size >> 10), t->n,
         t->sections[0].length, (const char *)t->data + t->sections[0].name, (unsigned)(plat_ms() - t0));
    if (size > (4u << 20) && town_is_big()) pack_beside(t);
    return t;
}

// ---- the small file the game gets to read -------------------------------------------------------------------------------
typedef struct { const uint8_t *data; uint32_t size; } Part;
typedef struct { uintptr_t *functions; Part part[3]; uint32_t at, size; } SmallFile;

static uint32_t small_read(SmallFile *f, uint8_t *to, uint32_t n) {
    uint32_t done = 0, start = 0;
    for (int i = 0; i < 3; start += f->part[i++].size) {
        if (f->at < start || f->at - start >= f->part[i].size || done == n) continue;
        uint32_t k = f->part[i].size - (f->at - start);
        if (k > n - done) k = n - done;
        memcpy(to + done, f->part[i].data + (f->at - start), k);
        done += k;
        f->at += k;
    }
    return done;
}
static uint32_t small_at_end(SmallFile *f) { return f->at >= f->size; }
static void small_seek(SmallFile *f, uint32_t to) { f->at = to; }
static uint32_t small_other(void) { LOGW("text", "the game asks a text file for something unknown"); return 0; }

static void *find_in(const TextFile *t, void *pool, const GameString *section, const GameString *key, int what, uintptr_t *functions) {
    const Section *s = NULL;
    size_t n = length_of(section);
    for (int i = 0; i < t->n && !s; i++)
        if (t->sections[i].length == n && !memcmp((t->data ? t->data : t->names) + t->sections[i].name, section->text, n)) s = &t->sections[i];
    if (!s) return NULL;                         // what the game's own finds at the end of the file

    uint8_t *own;
    const uint8_t *texts = texts_of(t, s, &own);
    if (!texts) return NULL;
    // what 0: one text of the section; 1 and 2: all of them are wanted
    uint32_t from = s->first, end = s->end, count = s->count;
    if (!what) {
        n = length_of(key);
        for (; from < s->end; from = skip_text(texts, t->size, from))
            if (texts[from] == n && !memcmp(texts + from + 1, key->text, n)) break;
        if (from >= s->end) { heap_give(own); return NULL; }
        end = skip_text(texts, t->size, from);
        count = 1;
    }
    uint8_t head[6 + 1 + 255 + 4], *h = head;
    memcpy(h, "SBTP\1", 6);
    h += 6;
    *h++ = s->length;
    memcpy(h, (t->data ? t->data : t->names) + s->name, s->length);
    h += s->length;
    for (int shift = 24; shift >= 0; shift -= 8) *h++ = (uint8_t)(count >> shift);
    SmallFile small = { .functions = functions, .part = { { head, (uint32_t)(h - head) }, { texts + from, end - from } } };
    small.size = small.part[0].size + small.part[1].size;
    void *found = g_find(pool, &small, section, key, what);
    heap_give(own);
    return found;
}
static void *find_text(void *pool, PackedFile *file, const GameString *section, const GameString *key, int what) {
    static uintptr_t functions[DO_COUNT];
    pthread_mutex_lock(&g_lock);
    if (!functions[0]) {
        for (int i = 0; i < DO_COUNT; i++) functions[i] = (uintptr_t)small_other;
        functions[DO_READ] = (uintptr_t)small_read;
        functions[DO_AT_END] = (uintptr_t)small_at_end;
        functions[DO_SEEK] = (uintptr_t)small_seek;
    }
    TextFile *t = text_file(file);
    if (t) t->users++;                           // (a file stays once it is there, but it may be packed)
    pthread_mutex_unlock(&g_lock);
    if (!t) return g_find(pool, file, section, key, what);
    void *found = find_in(t, pool, section, key, what, functions);
    pthread_mutex_lock(&g_lock);
    t->users--;
    pthread_mutex_unlock(&g_lock);
    return found;
}

void texts_apply(const SoModule *scorpio) {
    if (!scorpio) return;
    g_base = scorpio->base;
    if (memcmp((const void *)(g_base + FIND_TEXT), g_find_code, sizeof g_find_code)) {
        LOGW("patch", "texts are looked up the slow way: the library is not the one it was written for");
        return;
    }
    g_find = (FindText)so_hook_keep(g_base + FIND_TEXT, (void *)find_text);
    if (g_find) LOGI("patch", "texts are looked up in memory");
}
