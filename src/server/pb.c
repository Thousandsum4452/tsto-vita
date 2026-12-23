#include "pb.h"
#include <stdlib.h>
#include <string.h>

void pb_init(PbOut *o) { memset(o, 0, sizeof *o); }
void pb_free(PbOut *o) { free(o->data); memset(o, 0, sizeof *o); }

static void put(PbOut *o, const void *d, size_t n) {
    if (o->failed) return;
    if (o->len + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 256;
        while (cap < o->len + n) cap *= 2;
        uint8_t *p = realloc(o->data, cap);
        if (!p) { o->failed = true; return; }
        o->data = p;
        o->cap = cap;
    }
    memcpy(o->data + o->len, d, n);
    o->len += n;
}

static void put_varint(PbOut *o, uint64_t v) {
    uint8_t b[10];
    size_t n = 0;
    do { b[n++] = (uint8_t)((v & 0x7f) | (v > 0x7f ? 0x80 : 0)); v >>= 7; } while (v);
    put(o, b, n);
}

void pb_varint_field(PbOut *o, int field, uint64_t v) {
    put_varint(o, (uint64_t)field << 3 | 0);
    put_varint(o, v);
}

void pb_bytes_field(PbOut *o, int field, const void *data, size_t n) {
    put_varint(o, (uint64_t)field << 3 | 2);
    put_varint(o, n);
    if (n) put(o, data, n);
}

void pb_string_field(PbOut *o, int field, const char *text) { pb_bytes_field(o, field, text, strlen(text)); }

void pb_raw(PbOut *o, const void *data, size_t n) { if (n) put(o, data, n); }

void pb_in(PbIn *in, const void *data, size_t n) {
    in->p = data;
    in->end = in->p + n;
}

static bool get_varint(PbIn *in, uint64_t *v) {
    uint64_t r = 0;
    for (int shift = 0; shift < 64; shift += 7) {
        if (in->p >= in->end) return false;
        uint8_t c = *in->p++;
        r |= (uint64_t)(c & 0x7f) << shift;
        if (!(c & 0x80)) { *v = r; return true; }
    }
    return false;
}

bool pb_next(PbIn *in, PbField *f) {
    uint64_t tag;
    if (in->p >= in->end || !get_varint(in, &tag)) return false;
    memset(f, 0, sizeof *f);
    f->field = (int)(tag >> 3);
    f->wire = (int)(tag & 7);
    switch (f->wire) {
    case 0: return get_varint(in, &f->v);
    case 1:
        if (in->end - in->p < 8) return false;
        memcpy(&f->v, in->p, 8);
        in->p += 8;
        return true;
    case 2: {
        uint64_t n;
        if (!get_varint(in, &n) || n > (uint64_t)(in->end - in->p)) return false;
        f->data = in->p;
        f->len = (size_t)n;
        in->p += n;
        return true;
    }
    case 5: {
        if (in->end - in->p < 4) return false;
        uint32_t v;
        memcpy(&v, in->p, 4);
        f->v = v;
        in->p += 4;
        return true;
    }
    default: return false;
    }
}

const char *pb_find_string(const void *msg, size_t n, int field, char *out, size_t out_n) {
    PbIn in;
    PbField f;
    if (out_n) out[0] = 0;
    pb_in(&in, msg, n);
    while (pb_next(&in, &f)) {
        if (f.field == field && f.wire == 2) {
            size_t k = f.len < out_n - 1 ? f.len : out_n - 1;
            memcpy(out, f.data, k);
            out[k] = 0;
            break;
        }
    }
    return out;
}
