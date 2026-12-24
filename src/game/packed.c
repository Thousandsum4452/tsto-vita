// The game's packed files, read by our own threads: sounds.c and pictures.c.
#include "packed.h"
#include "../android/bionic.h"
#include "../../libs/libdeflate/libdeflate.h"

_Static_assert((offsetof(PackedFile, open) == 28 && offsetof(PackedFile, package) == 96 && offsetof(PackedFile, entry) == 100 && offsetof(PackedFile, packed_at) == 108 &&
                offsetof(Package, file) == 32) || sizeof(void *) != 4, "the game's layout");
_Static_assert(offsetof(ZipEntry, offset) == 8 && offsetof(ZipEntry, size) == 24, "the game's layout");

static uintptr_t g_base;
static void (*g_lock)(void *), (*g_unlock)(void *);
static void **g_zip_lock;                        // the game reads from one package at a time

bool packed_is(const PackedFile *f) { return g_base && f && f->functions[DO_READ] == g_base + 0x12eb878u && f->open && f->entry && f->package && f->package->file; }
const char *packed_text(uint32_t n) { return (**(const char *const *const *const *)(g_base + 0x1a45a8cu))[n]; }

// The lock is only held for a piece at a time, so whoever else wants to read needn't wait for a big file
static bool read_packed(const PackedFile *f, uint8_t *to) {
    enum { STEP = 64 << 10 };
    const ZipEntry *e = f->entry;
    GameFile *zip = f->package->file;
    bool ok = true;
    for (uint32_t at = 0; ok && at < e->packed_size; ) {
        const uint32_t n = e->packed_size - at < STEP ? e->packed_size - at : STEP;
        g_lock(*g_zip_lock);
        ((void (*)(void *, uint32_t))zip->functions[DO_SEEK])(zip, e->offset + at);
        ok = ((uint32_t (*)(void *, void *, uint32_t))zip->functions[DO_READ])(zip, to + at, n) == n;
        g_unlock(*g_zip_lock);
        at += n;
    }
    return ok;
}
bool packed_read_all(PackedFile *f, void *to) {
    const ZipEntry *e = f->entry;
    if (e->method == STORED) return e->packed_size == e->size && read_packed(f, to);
    if (e->method != DEFLATED) return false;
    uint8_t *packed = heap_take(e->packed_size);
    struct libdeflate_decompressor *d = packed ? libdeflate_alloc_decompressor() : NULL;
    const bool ok = d && read_packed(f, packed) && libdeflate_deflate_decompress(d, packed, e->packed_size, to, e->size, NULL) == LIBDEFLATE_SUCCESS;
    if (d) libdeflate_free_decompressor(d);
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
