#include "zip.h"
#include "../core/log.h"
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <zlib.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool zip_open(Zip *z, const char *path) {
    memset(z, 0, sizeof *z);
    z->f = fopen(path, "rb");
    if (!z->f) return false;
    // The end-of-central-directory record is the last 22 bytes, or up to 64 KB before the end when a comment
    // follows it: the last 1 KB first (this is done for a thousand content packages)
    fseek(z->f, 0, SEEK_END);
    long size = ftell(z->f), eocd = -1;
    uint8_t *buf = malloc(65557);
    for (long most = 1024; buf && eocd < 0; most = 65557) {
        long tail = size < most ? size : most;
        fseek(z->f, size - tail, SEEK_SET);
        if (fread(buf, 1, (size_t)tail, z->f) != (size_t)tail) break;
        for (long i = tail - 22; i >= 0; i--) if (rd32(buf + i) == 0x06054b50) { eocd = i; break; }
        if (tail == size || most == 65557) break;
    }
    if (eocd < 0) { free(buf); LOGE("zip", "%s is not a zip file", path); zip_close(z); return false; }
    uint32_t count = rd16(buf + eocd + 10), cd_size = rd32(buf + eocd + 12), cd_off = rd32(buf + eocd + 16);
    free(buf);
    uint8_t *cd = malloc(cd_size);
    fseek(z->f, (long)cd_off, SEEK_SET);
    if (fread(cd, 1, cd_size, z->f) != cd_size) { free(cd); zip_close(z); return false; }
    z->entries = calloc(count ? count : 1, sizeof *z->entries);
    uint32_t p = 0;
    for (uint32_t i = 0; i < count && p + 46 <= cd_size; i++) {
        const uint8_t *h = cd + p;
        if (rd32(h) != 0x02014b50) break;
        ZipEntry *e = &z->entries[z->count];
        uint16_t nlen = rd16(h + 28), xlen = rd16(h + 30), clen = rd16(h + 32);
        e->method = rd16(h + 10);
        e->crc = rd32(h + 16);
        e->comp_size = rd32(h + 20);
        e->size = rd32(h + 24);
        e->local_offset = rd32(h + 42);
        if (nlen < sizeof e->name) {
            memcpy(e->name, h + 46, nlen);
            e->name[nlen] = 0;
            z->count++;
        }
        p += 46u + nlen + xlen + clen;
    }
    free(cd);
    LOGD("zip", "%s: %d entries", path, z->count);
    return z->count > 0;
}

void zip_close(Zip *z) {
    if (z->f) fclose(z->f);
    free(z->entries);
    memset(z, 0, sizeof *z);
}

const ZipEntry *zip_find(const Zip *z, const char *name) {
    for (int i = 0; i < z->count; i++) if (!strcmp(z->entries[i].name, name)) return &z->entries[i];
    return NULL;
}

static bool seek_data(Zip *z, const ZipEntry *e) {
    uint8_t lh[30];
    fseek(z->f, (long)e->local_offset, SEEK_SET);
    if (fread(lh, 1, 30, z->f) != 30 || rd32(lh) != 0x04034b50) return false;
    fseek(z->f, (long)e->local_offset + 30 + rd16(lh + 26) + rd16(lh + 28), SEEK_SET);
    return true;
}

bool mkdirs_for(const char *file_path) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s", file_path);
    char *last = strrchr(tmp, '/');
    if (!last) return true;
    *last = 0;
    for (char *p = tmp; *p; p++) {
        if (*p == '/' && p > tmp && p[-1] != ':') { *p = 0; mkdir(tmp, 0777); *p = '/'; }
    }
    mkdir(tmp, 0777);
    return true;
}

// Streams an entry through fn(data, n) in pieces; checks the CRC.
static bool stream(Zip *z, const ZipEntry *e, bool (*fn)(const void *, size_t, void *), void *ctx,
                   void (*progress)(uint64_t, uint64_t, void *), void *u) {
    if (!seek_data(z, e) || (e->method != 0 && e->method != 8)) return false;
    enum { IN = 64 * 1024, OUT = 256 * 1024 };
    uint8_t *in = malloc(IN), *out = malloc(OUT);
    uint32_t left = e->comp_size, crc = (uint32_t)crc32(0, NULL, 0);
    uint64_t done = 0;
    bool ok = true;
    if (e->method == 0) {
        while (ok && left) {
            size_t k = left < IN ? left : IN;
            if (fread(in, 1, k, z->f) != k) { ok = false; break; }
            crc = (uint32_t)crc32(crc, in, (uInt)k);
            ok = fn(in, k, ctx);
            left -= (uint32_t)k;
            done += k;
            if (progress) progress(done, e->size, u);
        }
    } else {
        z_stream s;
        memset(&s, 0, sizeof s);
        inflateInit2(&s, -15);                    // raw deflate
        int r = Z_OK;
        while (ok && r != Z_STREAM_END) {
            if (!s.avail_in && left) {
                size_t k = left < IN ? left : IN;
                if (fread(in, 1, k, z->f) != k) { ok = false; break; }
                s.next_in = in;
                s.avail_in = (uInt)k;
                left -= (uint32_t)k;
            }
            s.next_out = out;
            s.avail_out = OUT;
            r = inflate(&s, Z_NO_FLUSH);
            if (r != Z_OK && r != Z_STREAM_END) { ok = false; break; }
            size_t got = OUT - s.avail_out;
            if (got) {
                crc = (uint32_t)crc32(crc, out, (uInt)got);
                ok = fn(out, got, ctx);
                done += got;
                if (progress) progress(done, e->size, u);
            }
            if (!s.avail_in && !left && r != Z_STREAM_END && got == 0) { ok = false; break; }
        }
        inflateEnd(&s);
    }
    free(in);
    free(out);
    if (ok && crc != e->crc) { LOGE("zip", "%s: damaged (CRC)", e->name); ok = false; }
    return ok;
}

bool zip_stream(Zip *z, const ZipEntry *e, bool (*fn)(const void *, size_t, void *), void *ctx) {
    return stream(z, e, fn, ctx, NULL, NULL);
}

static bool to_file(const void *p, size_t n, void *ctx) { return fwrite(p, 1, n, ctx) == n; }

bool zip_extract(Zip *z, const ZipEntry *e, const char *dest, void (*progress)(uint64_t, uint64_t, void *), void *u) {
    char tmp[512];
    snprintf(tmp, sizeof tmp, "%s.part", dest);
    mkdirs_for(dest);
    FILE *f = fopen(tmp, "wb");
    if (!f) { LOGE("zip", "cannot write %s", tmp); return false; }
    bool ok = stream(z, e, to_file, f, progress, u);
    if (fclose(f) != 0) ok = false;
    if (!ok) { remove(tmp); LOGE("zip", "could not extract %s", e->name); return false; }
    remove(dest);
    if (rename(tmp, dest) != 0) { LOGE("zip", "cannot rename %s", tmp); return false; }
    return true;
}

typedef struct { uint8_t *buf; size_t n, cap; } MemOut;
static bool to_mem(const void *p, size_t n, void *ctx) {
    MemOut *m = ctx;
    if (m->n + n > m->cap) return false;
    memcpy(m->buf + m->n, p, n);
    m->n += n;
    return true;
}

void *zip_read(Zip *z, const ZipEntry *e, size_t *size) {
    MemOut m = { malloc(e->size ? e->size : 1), 0, e->size };
    if (!stream(z, e, to_mem, &m, NULL, NULL) || m.n != e->size) { free(m.buf); return NULL; }
    *size = m.n;
    return m.buf;
}
