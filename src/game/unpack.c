// The game's packed files (zip entries), unpacked faster.
//
// On the way to the town the game unpacks 320 MB: pictures, scripts, texts. It does so with zlib, and pictures even in steps of
// 4 KB. For that zlib keeps a copy of the last 32 KB it wrote, so all of it is copied once more, and each file costs 40 KB of
// memory to get and give back.
//
// Nearly always a file is wanted as a whole. Then it is unpacked here in one go, straight to where the game wants it, by
// libdeflate (libs/libdeflate), which is made for that. Everything else goes the game's own way.
#include "unpack.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include "../../libs/libdeflate/libdeflate.h"
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

// The game's file objects, as far as they are used here
enum { DO_READ = 2, DO_SEEK = 19 };                                          // places in their table of functions
typedef struct { uintptr_t *functions; } GameFile;
typedef struct { uint32_t name[2], offset; uint16_t method, unused; uint32_t crc, packed_size, size; } ZipEntry;
typedef struct { uint32_t a[8]; GameFile *file; } Package;
typedef struct {
    uintptr_t *functions;
    uint32_t a[2], at;                           // at: in the unpacked file
    uint32_t b[3];
    uint8_t open, c[3];
    uint32_t zlib[14];
    uint32_t d[2];
    Package *package;
    ZipEntry *entry;
    void *input;                                 // what zlib still has to unpack
    uint32_t packed_at;                          // how much of the packed file has been read
} PackedFile;
_Static_assert(offsetof(PackedFile, open) == 28 && offsetof(PackedFile, package) == 96 && offsetof(PackedFile, entry) == 100 &&
               offsetof(PackedFile, packed_at) == 108 && offsetof(Package, file) == 32 && offsetof(ZipEntry, size) == 24, "the game's layout");
enum { DEFLATED = 8 };

typedef uint32_t (*Read)(PackedFile *f, void *to, uint32_t n);
static Read g_read;
static void (*g_lock)(void *), (*g_unlock)(void *);
static void **g_zip_lock;                        // the game reads from one package at a time

static uint32_t do_read(void *f, void *to, uint32_t n) { return ((uint32_t (*)(void *, void *, uint32_t))((GameFile *)f)->functions[DO_READ])(f, to, n); }

// The whole file at once; false: not possible, nothing has changed
static bool unpack(PackedFile *f, void *to) {
    static struct libdeflate_decompressor *d;    // (all under the lock)
    static uint8_t *packed;
    static uint32_t room;
    const ZipEntry *e = f->entry;
    GameFile *zip = f->package->file;
    if (!d && !(d = libdeflate_alloc_decompressor())) return false;
    if (e->packed_size > room) {
        free(packed);
        packed = malloc(e->packed_size);
        room = packed ? e->packed_size : 0;
        if (!packed) return false;
    }
    ((void (*)(void *, uint32_t))zip->functions[DO_SEEK])(zip, e->offset);   // (the game looks for its place before every read too)
    bool ok = do_read(zip, packed, e->packed_size) == e->packed_size &&
              libdeflate_deflate_decompress(d, packed, e->packed_size, to, e->size, NULL) == LIBDEFLATE_SUCCESS;
    if (room > (1u << 20)) { free(packed); packed = NULL; room = 0; }
    return ok;
}

static uint32_t packed_read(PackedFile *f, void *to, uint32_t n) {
    if (f->open && f->package && f->package->file && f->entry && !f->at && !f->packed_at && f->entry->method == DEFLATED && f->entry->size && n >= f->entry->size) {
        uint64_t begun = work_begin();
        g_lock(*g_zip_lock);
        bool ok = unpack(f, to);
        if (ok) { f->at = f->entry->size; f->packed_at = f->entry->packed_size; }
        g_unlock(*g_zip_lock);
        work_end(WORK_UNPACK, begun, f->entry->size);
        if (ok) return f->at;
    }
    return g_read(f, to, n);
}

// A picture: the game made room for it and filled that with zeros, then read it in steps of 4 KB
static void *whole_picture(GameFile *f, uint32_t size, uint32_t *got) {
    void *to = malloc(size ? size : 1);
    *got = 0;
    while (to && *got < size) {
        uint32_t n = do_read(f, (char *)to + *got, size - *got);
        if (!n) break;
        *got += n;
    }
    if (to && *got < size) memset((char *)to + *got, 0, size - *got);
    return to;
}

#define PACKED_READ 0x12eb878u
#define PICTURE 0x12ff06cu
#define LOCK 0x12ec354u
#define UNLOCK 0x12ec35cu
#define ZIP_LOCK_FROM 0x12eb89cu                 // where the game works out the place of the lock,
#define ZIP_LOCK_BY 0x12ebb1cu                   // and how far away that is
static const uint32_t g_read_code[8] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd00cu, 0xe1a06000u, 0xe59f028cu, 0xe1a09002u, 0xe1a08001u, 0xe79f0000u };
static const uint32_t g_picture_code[8] = { 0xe3a00001u /* mov r0, #1 */, 0xe1a01004u /* mov r1, r4 */, 0, 0xe1a0a000u /* mov sl, r0 */,
                                            0xe3540000u /* cmp r4, #0 */, 0x0a000030u, 0xe58d5010u, 0xe3a05a01u /* mov r5, #4096 */ };

static void patch_pictures(uintptr_t at) {
    uint32_t to = (uint32_t)(uintptr_t)whole_picture;
    const uint32_t code[] = {
        0xe1a00007u /* mov r0, r7: the file */, 0xe1a01004u /* mov r1, r4: its size */, 0xe1a0200du /* mov r2, sp */,
        0xe300c000u | (to & 0xf000u) << 4 | (to & 0xfffu), 0xe340c000u | (to >> 28) << 16 | (to >> 16 & 0xfffu) /* ip: whole_picture */,
        0xe12fff3cu /* blx ip */, 0xe1a0a000u /* mov sl, r0 */, 0xe59d6000u /* ldr r6, [sp]: how much came */,
        0xe35a0000u /* cmp sl, #0 */, 0x03a06000u /* moveq r6, #0 */, 0xea00000fu /* b: behind the loop */ };
    plat_code_write((void *)at, code, sizeof code);
    plat_flush_code((void *)at, sizeof code);
}

void unpack_apply(const SoModule *m) {
    if (!m) return;
    const uint32_t *picture = (const uint32_t *)(m->base + PICTURE);
    bool ok = !memcmp((const void *)(m->base + PACKED_READ), g_read_code, sizeof g_read_code);
    for (int i = 0; i < 8; i++) if (i != 2 && picture[i] != g_picture_code[i]) ok = false;
    if (ok) {
        g_lock = (void (*)(void *))(m->base + LOCK);
        g_unlock = (void (*)(void *))(m->base + UNLOCK);
        g_zip_lock = (void **)(m->base + ZIP_LOCK_FROM + *(const uint32_t *)(m->base + ZIP_LOCK_BY));
        g_read = (Read)so_hook_keep(m->base + PACKED_READ, (void *)packed_read);
    }
    if (!g_read) { LOGW("patch", "packed files are read the slow way: the library is not the one it was written for"); return; }
    patch_pictures(m->base + PICTURE);
    LOGI("patch", "packed files are unpacked in one go");
}
