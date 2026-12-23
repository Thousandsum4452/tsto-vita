#include "manifest.h"
#include "../core/log.h"
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

// ---- string pools (UTF-8 or UTF-16) -----------------------------------------------------------------
typedef struct { const uint8_t *chunk; uint32_t count, flags, strings_start; const uint8_t *offsets; } Pool;

static bool pool_init(Pool *p, const uint8_t *chunk, size_t avail) {
    if (avail < 28 || rd16(chunk) != 0x0001) return false;
    p->chunk = chunk;
    p->count = rd32(chunk + 8);
    p->flags = rd32(chunk + 16);
    p->strings_start = rd32(chunk + 20);
    p->offsets = chunk + rd16(chunk + 2);
    return true;
}

// Copies string i as UTF-8 into out.
static const char *pool_get(const Pool *p, uint32_t i, char *out, size_t n) {
    out[0] = 0;
    if (!p->chunk || i >= p->count) return out;
    const uint8_t *s = p->chunk + p->strings_start + rd32(p->offsets + 4 * i);
    size_t k = 0;
    if (p->flags & 0x100) {                       // UTF-8: char count, then byte count
        s += (s[0] & 0x80) ? 2 : 1;
        size_t len = s[0];
        if (s[0] & 0x80) { len = (size_t)(s[0] & 0x7f) << 8 | s[1]; s++; }
        s++;
        for (; k < len && k + 1 < n; k++) out[k] = (char)s[k];
    } else {                                      // UTF-16
        size_t len = rd16(s);
        s += 2;
        if (len & 0x8000) { len = (len & 0x7fff) << 16 | rd16(s); s += 2; }
        for (size_t j = 0; j < len; j++) {
            uint32_t c = rd16(s + 2 * j);
            if (c < 0x80) { if (k + 1 >= n) break; out[k++] = (char)c; }
            else if (c < 0x800) { if (k + 2 >= n) break; out[k++] = (char)(0xC0 | c >> 6); out[k++] = (char)(0x80 | (c & 63)); }
            else { if (k + 3 >= n) break; out[k++] = (char)(0xE0 | c >> 12); out[k++] = (char)(0x80 | ((c >> 6) & 63)); out[k++] = (char)(0x80 | (c & 63)); }
        }
    }
    out[k < n ? k : n - 1] = 0;
    return out;
}

// ---- resources.arsc: a string, integer or boolean resource by id (default configuration first) -----------------------------
static bool arsc_string(const uint8_t *a, size_t n, uint32_t resid, char *out, size_t outn) {
    if (!a || n < 12 || rd16(a) != 0x0002) return false;
    Pool global = {0};
    size_t off = rd16(a + 2);
    bool found = false;
    while (off + 8 <= n && !found) {
        uint16_t type = rd16(a + off);
        uint32_t size = rd32(a + off + 4);
        if (size < 8 || off + size > n) break;
        if (type == 0x0001 && !global.chunk) pool_init(&global, a + off, n - off);
        else if (type == 0x0200 && rd32(a + off + 8) == (resid >> 24)) {
            const uint8_t *pkg = a + off;
            size_t p = rd16(pkg + 2);
            uint32_t want_type = (resid >> 16) & 0xff, want_entry = resid & 0xffff;
            int pass;
            for (pass = 0; pass < 2 && !found; pass++) {      // pass 0: default config only; pass 1: any
                size_t q = p;
                while (q + 8 <= size) {
                    uint16_t ct = rd16(pkg + q);
                    uint32_t cs = rd32(pkg + q + 4);
                    if (cs < 8 || q + cs > size) break;
                    if (ct == 0x0201 && pkg[q + 8] == want_type && !(pkg[q + 9] & 1)) {
                        const uint8_t *t = pkg + q;
                        uint32_t count = rd32(t + 12), entries = rd32(t + 16);
                        uint32_t cfg_size = rd32(t + 20);
                        bool is_default = true;
                        for (uint32_t b = 4; b < cfg_size && 20 + b < rd16(t + 2); b++) if (t[20 + b]) { is_default = false; break; }
                        if ((pass == 1 || is_default) && want_entry < count) {
                            uint32_t eo = rd32(t + rd16(t + 2) + 4 * want_entry);
                            if (eo != 0xffffffffu) {
                                const uint8_t *e = t + entries + eo;
                                uint8_t vt = e[8 + 3];
                                uint32_t vd = rd32(e + 8 + 4);
                                if (!(rd16(e + 2) & 1)) {             // a simple entry: its value as text
                                    if (vt == 0x03) pool_get(&global, vd, out, outn);
                                    else if (vt == 0x12) snprintf(out, outn, "%s", vd ? "true" : "false");
                                    else if (vt >= 0x10 && vt <= 0x1f) snprintf(out, outn, "%d", (int32_t)vd);
                                    else break;
                                    found = true;
                                    break;
                                }
                            }
                        }
                    }
                    q += cs;
                }
            }
        }
        off += size;
    }
    return found;
}

// Java's Float.toString for the values a manifest holds (0.5 -> "0.5", 1 -> "1.0", 3.8e11 -> "3.80286861E11")
static void java_float(float v, char *out, size_t n) {
    if (v == floorf(v) && fabsf(v) < 1e7f) { snprintf(out, n, "%.1f", (double)v); return; }
    for (int prec = 1; prec <= 9; prec++) {
        char buf[48];
        bool sci = fabsf(v) >= 1e7f || (v != 0 && fabsf(v) < 1e-3f);
        if (sci) snprintf(buf, sizeof buf, "%.*E", prec - 1, (double)v);
        else snprintf(buf, sizeof buf, "%.*g", prec, (double)v);
        if (strtof(buf, NULL) == v) {
            if (sci) {                                // 3.80286861E+11 -> 3.80286861E11
                char *e = strchr(buf, 'E');
                if (e && e[1] == '+') memmove(e + 1, e + 2, strlen(e + 2) + 1);
                if (e && !strchr(buf, '.')) { char tmp[48]; *e = 0; snprintf(tmp, sizeof tmp, "%s.0E%s", buf, e + 1); snprintf(buf, sizeof buf, "%s", tmp); }
            } else if (!strchr(buf, '.')) strncat(buf, ".0", sizeof buf - strlen(buf) - 1);
            snprintf(out, n, "%s", buf);
            return;
        }
    }
    snprintf(out, n, "%g", (double)v);
}

typedef struct { char *buf; size_t n, cap; } Text;
static void text_add(Text *t, const char *k, const char *v) {
    size_t need = strlen(k) + strlen(v) + 3;
    if (t->n + need >= t->cap) {
        t->cap = (t->cap + need) * 2;
        t->buf = realloc(t->buf, t->cap);
    }
    t->n += (size_t)snprintf(t->buf + t->n, t->cap - t->n, "%s=%s\n", k, v);
}

char *manifest_init_meta(const void *axml_v, size_t n, const void *arsc, size_t arsc_n) {
    const uint8_t *x = axml_v;
    if (n < 8 || rd16(x) != 0x0003) { LOGE("setup", "the manifest is not binary XML"); return NULL; }
    Pool pool = {0};
    const uint8_t *resmap = NULL;
    uint32_t resmap_count = 0;
    char names[8][32];                            // open element names, by depth
    int depth = 0;
    Text out = {0};
    int entries = 0;
    for (size_t off = rd16(x + 2); off + 8 <= n;) {
        uint16_t type = rd16(x + off);
        uint32_t size = rd32(x + off + 4);
        if (size < 8 || off + size > n) break;
        const uint8_t *c = x + off;
        if (type == 0x0001) pool_init(&pool, c, n - off);
        else if (type == 0x0180) { resmap = c + 8; resmap_count = (size - 8) / 4; }
        else if (type == 0x0102) {                // start of an element
            const uint8_t *ext = c + 16;
            char ename[32];
            pool_get(&pool, rd32(ext + 4), ename, sizeof ename);
            bool meta = !strcmp(ename, "meta-data") && depth >= 1 && !strcmp(names[depth - 1], "application");
            if (meta) {
                char key[256] = "", val[512] = "";
                bool have_val = false;
                uint16_t astart = rd16(ext + 8), asize = rd16(ext + 10), acount = rd16(ext + 12);
                for (uint16_t i = 0; i < acount; i++) {
                    const uint8_t *at = ext + astart + (size_t)i * asize;
                    uint32_t name_idx = rd32(at + 4), raw = rd32(at + 8), data = rd32(at + 16);
                    uint8_t dtype = at[15];
                    uint32_t resid = name_idx < resmap_count ? rd32(resmap + 4 * name_idx) : 0;
                    char aname[64];
                    pool_get(&pool, name_idx, aname, sizeof aname);
                    bool is_name = resid == 0x01010003 || (!resid && !strcmp(aname, "name"));
                    bool is_value = resid == 0x01010024 || (!resid && !strcmp(aname, "value"));
                    bool is_resource = resid == 0x01010025 || (!resid && !strcmp(aname, "resource"));
                    if (is_name) pool_get(&pool, raw != 0xffffffffu ? raw : data, key, sizeof key);
                    else if (is_value || is_resource) {
                        have_val = true;
                        switch (dtype) {
                        case 0x03: pool_get(&pool, raw != 0xffffffffu ? raw : data, val, sizeof val); break;
                        case 0x12: snprintf(val, sizeof val, "%s", data ? "true" : "false"); break;
                        case 0x04: { float f; memcpy(&f, &data, 4); java_float(f, val, sizeof val); break; }
                        case 0x01:                    // a resource: a string's text, else its number
                            if (!is_value || !arsc_string(arsc, arsc_n, data, val, sizeof val)) snprintf(val, sizeof val, "%u", data);
                            break;
                        default: snprintf(val, sizeof val, "%d", (int32_t)data); break;
                        }
                    }
                }
                if (key[0] && have_val) { text_add(&out, key, val); entries++; }
            }
            if (depth < 8) snprintf(names[depth], sizeof names[0], "%s", ename);
            depth++;
        } else if (type == 0x0103) {
            if (depth > 0) depth--;
        }
        off += size;
    }
    LOGI("setup", "manifest: %d settings for the game", entries);
    if (!out.buf) out.buf = calloc(1, 1);
    return out.buf;
}
