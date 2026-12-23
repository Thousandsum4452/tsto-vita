// See pack.h. zlib packs, libdeflate (much faster) unpacks.
#include "pack.h"
#include "../../libs/libdeflate/libdeflate.h"
#include <zlib.h>

size_t pack(void *to, size_t room, const void *from, size_t n) {
    z_stream z = { .next_in = (Bytef *)(uintptr_t)from, .avail_in = (uInt)n, .next_out = to, .avail_out = (uInt)(room < n - n / 4 ? room : n - n / 4) };
    if (deflateInit2(&z, 1, Z_DEFLATED, -15, 8, Z_DEFAULT_STRATEGY) != Z_OK) return 0;
    bool ok = deflate(&z, Z_FINISH) == Z_STREAM_END;                         // (only when a quarter is saved)
    size_t size = z.total_out;
    deflateEnd(&z);
    return ok ? size : 0;
}

bool pack_open(void *to, size_t n, const void *from, size_t packed) {
    struct libdeflate_decompressor *d = libdeflate_alloc_decompressor();
    bool ok = d && libdeflate_deflate_decompress(d, from, packed, to, n, NULL) == LIBDEFLATE_SUCCESS;
    if (d) libdeflate_free_decompressor(d);
    return ok;
}
