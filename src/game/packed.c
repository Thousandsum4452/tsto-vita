// The game's packed files, read by our own threads: sounds.c and pictures.c.
#include "packed.h"
#include "../android/bionic.h"
#include "../android/readfile.h"
#include "../../libs/libdeflate/libdeflate.h"

_Static_assert((offsetof(PackedFile, open) == 28 && offsetof(PackedFile, package) == 96 && offsetof(PackedFile, entry) == 100 && offsetof(PackedFile, packed_at) == 108 &&
                offsetof(Package, file) == 32) || sizeof(void *) != 4, "the game's layout");
_Static_assert(offsetof(ZipEntry, offset) == 8 && offsetof(ZipEntry, size) == 24, "the game's layout");

static uintptr_t g_base;
static void (*g_lock)(void *), (*g_unlock)(void *);
static void **g_zip_lock;                        // the game reads from one package at a time

bool packed_is(const PackedFile *f) { return g_base && f && f->functions[DO_READ] == g_base + 0x12eb878u && f->open && f->entry && f->package && f->package->file; }
const char *packed_text(uint32_t n) { return (**(const char *const *const *const *)(g_base + 0x1a45a8cu))[n]; }

// The package's file is read beside the game, which has one place for reading in each and a lock for all of them: so the frame doesn't wait until a thread
// has its picture from the card, and the other way round
typedef struct { uint32_t a[8]; const char *path; } CardFile;
_Static_assert(offsetof(CardFile, path) == 32, "the game's layout");
static bool package_of(const GameFile *zip, RfPackage *package) {
    const char *path = ((const CardFile *)(const void *)zip)->path;
    char host[512];
    if (!path || *path != '/' || !g_known_files.open) return false;
    bionic_path(path, host, sizeof host);
    FILE *f = g_known_files.open(host);          // (nothing is opened on the card for that)
    const bool ok = rf_package(f, package);
    if (f) rf_close(f);
    return ok;
}
static bool read_packed(const PackedFile *f, uint8_t *to) {
    enum { STEP = 64 << 10 };
    const ZipEntry *e = f->entry;
    GameFile *zip = f->package->file;
    RfPackage package;
    if (package_of(zip, &package)) return rf_read_package(&package, e->offset, to, e->packed_size, true);
    bool ok = true;
    for (uint32_t at = 0; ok && at < e->packed_size; ) {                      // (the lock is only held for a piece at a time)
        const uint32_t n = e->packed_size - at < STEP ? e->packed_size - at : STEP;
        g_lock(*g_zip_lock);
        ((void (*)(void *, uint32_t))zip->functions[DO_SEEK])(zip, e->offset + at);
        ok = ((uint32_t (*)(void *, void *, uint32_t))zip->functions[DO_READ])(zip, to + at, n) == n;
        g_unlock(*g_zip_lock);
        at += n;
    }
    return ok;
}
uint8_t *packed_read_as_is(PackedFile *f) {
    const ZipEntry *e = f->entry;
    uint8_t *packed = e->method == DEFLATED ? heap_take(e->packed_size) : NULL;
    if (packed && read_packed(f, packed)) return packed;
    heap_give(packed);
    return NULL;
}
bool packed_unpack(const PackedFile *f, const uint8_t *packed, void *to) {
    struct libdeflate_decompressor *d = libdeflate_alloc_decompressor();
    const bool ok = d && libdeflate_deflate_decompress(d, packed, f->entry->packed_size, to, f->entry->size, NULL) == LIBDEFLATE_SUCCESS;
    if (d) libdeflate_free_decompressor(d);
    return ok;
}
bool packed_read_all(PackedFile *f, void *to) {
    const ZipEntry *e = f->entry;
    if (e->method == STORED) return e->packed_size == e->size && read_packed(f, to);
    uint8_t *packed = packed_read_as_is(f);
    const bool ok = packed && packed_unpack(f, packed, to);
    heap_give(packed);
    return ok;
}
void packed_done(PackedFile *f) {
    ((void (*)(void *))f->functions[DO_CLOSE])(f);
    ((void (*)(void *))f->functions[DO_DELETE])(f);
}

#define LOCK 0x12ec354u
#define UNLOCK 0x12ec35cu
#define ZIP_LOCK_FROM 0x12eb89cu                 // where the game works out the place of the lock,
#define ZIP_LOCK_BY 0x12ebb1cu                   // and how far away that is
void packed_apply(const SoModule *m) {           // (whoever uses it has looked whether this is the right library)
    if (!m) return;
    g_base = m->base;
    g_lock = (void (*)(void *))(m->base + LOCK);
    g_unlock = (void (*)(void *))(m->base + UNLOCK);
    g_zip_lock = (void **)(m->base + ZIP_LOCK_FROM + *(const uint32_t *)(m->base + ZIP_LOCK_BY));
}
