#pragma once
// Protobuf, just what the built-in server needs: writing messages field by field, and reading the
// fields of a message the game sent. The message formats are the game's own (its .proto descriptors,
// embedded in libscorpio; tools/extract_protos.py writes them out as text).
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- writing --------------------------------------------------------------------------------------
typedef struct {
    uint8_t *data;
    size_t len, cap;
    bool failed;                 // out of memory: the message is incomplete
} PbOut;

void pb_init(PbOut *o);
void pb_free(PbOut *o);
void pb_varint_field(PbOut *o, int field, uint64_t v);          // int32/int64/uint32/uint64/bool/enum
void pb_bytes_field(PbOut *o, int field, const void *data, size_t n);   // string/bytes/embedded message
void pb_string_field(PbOut *o, int field, const char *text);
void pb_raw(PbOut *o, const void *data, size_t n);               // fields that are written already

// ---- reading --------------------------------------------------------------------------------------
typedef struct {
    const uint8_t *p, *end;
} PbIn;

typedef struct {
    int field;
    int wire;                    // 0 varint, 1 64-bit, 2 length-delimited, 5 32-bit
    uint64_t v;                  // varint / fixed value
    const uint8_t *data;         // length-delimited: its bytes
    size_t len;
} PbField;

void pb_in(PbIn *in, const void *data, size_t n);
bool pb_next(PbIn *in, PbField *f);                              // false at the end or on bad input
// The first string field `field` of the message, copied into out (empty if there is none)
const char *pb_find_string(const void *msg, size_t n, int field, char *out, size_t out_n);
