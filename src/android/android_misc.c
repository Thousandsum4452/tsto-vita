// Android-only libraries other than libc: libjnigraphics (AndroidBitmap_*) and zlib (libz.so).
// Bitmaps are Java objects, so the fake Java side (src/jni) answers for them through a hook.
#include "bionic.h"
#include "../core/log.h"
#include <zlib.h>

BionicBitmapHook g_bionic_bitmap_hook;

typedef struct { uint32_t width, height, stride; int32_t format; uint32_t flags; } BBitmapInfo;

static int bm_get_info(void *env, void *jbitmap, BBitmapInfo *info) {
    (void)env;
    void *pixels;
    uint32_t w, h, stride;
    if (!g_bionic_bitmap_hook || !g_bionic_bitmap_hook(jbitmap, &w, &h, &stride, &pixels)) {
        LOGW("bitmap", "AndroidBitmap_getInfo on an unknown bitmap");
        return -1;                               // ANDROID_BITMAP_RESULT_BAD_PARAMETER
    }
    info->width = w;
    info->height = h;
    info->stride = stride;
    info->format = 1;                            // ANDROID_BITMAP_FORMAT_RGBA_8888
    info->flags = 0;
    return 0;
}
static int bm_lock(void *env, void *jbitmap, void **out) {
    (void)env;
    uint32_t w, h, stride;
    if (!g_bionic_bitmap_hook || !g_bionic_bitmap_hook(jbitmap, &w, &h, &stride, out)) return -1;
    return 0;
}
static int bm_unlock(void *env, void *jbitmap) { (void)env; (void)jbitmap; return 0; }

const SymEntry g_android_misc_syms[] = {
    SYM_AS("AndroidBitmap_getInfo", bm_get_info), SYM_AS("AndroidBitmap_lockPixels", bm_lock),
    SYM_AS("AndroidBitmap_unlockPixels", bm_unlock),
    SYM_END
};

// The game makes zlib ready for every packed file it opens (7 KB of memory), and then most are unpacked in another way
// (src/game/unpack.c). So for these, raw ones (window -15), that waits until zlib is really wanted.
static int late_init(z_streamp z, int window, const char *version, int size) {
    if (window != -MAX_WBITS) return inflateInit2_(z, window, version, size);
    z->state = NULL;
    z->msg = NULL;
    z->total_in = z->total_out = 0;
    return Z_OK;
}
static int late_inflate(z_streamp z, int flush) {
    if (!z->state && inflateInit2(z, -MAX_WBITS) != Z_OK) return Z_MEM_ERROR;
    return inflate(z, flush);
}
static int late_reset(z_streamp z) { return z->state ? inflateReset(z) : Z_OK; }
static int late_end(z_streamp z) { return z->state ? inflateEnd(z) : Z_OK; }

const SymEntry g_zlib_syms[] = {
    SYM(crc32), SYM(deflate), SYM(deflateEnd), SYM(deflateInit2_), SYM(deflateInit_), SYM(deflateReset),
    SYM_AS("inflate", late_inflate), SYM_AS("inflateEnd", late_end), SYM_AS("inflateInit2_", late_init), SYM(inflateInit_), SYM_AS("inflateReset", late_reset), SYM(zlibVersion),
    SYM_END
};
