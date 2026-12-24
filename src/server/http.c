#include "http.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>
#include "../../libs/libdeflate/libdeflate.h"

#define READ_TIMEOUT_MS 60000
#define MAX_BODY (64u * 1024 * 1024)

typedef struct { VConn *c; unsigned char buf[16384]; size_t len, pos; } Reader;

static int rd_fill(Reader *r) {
    if (r->pos > 0 && r->pos < r->len) { memmove(r->buf, r->buf + r->pos, r->len - r->pos); r->len -= r->pos; r->pos = 0; }
    else if (r->pos >= r->len) { r->len = r->pos = 0; }
    if (r->len == sizeof r->buf) return -1;
    int n = vconn_read(r->c, r->buf + r->len, sizeof r->buf - r->len, READ_TIMEOUT_MS);
    if (n > 0) r->len += (size_t)n;
    return n;
}

// A line without its CR LF; false at the end of the connection.
static bool rd_line(Reader *r, char *out, size_t n) {
    for (;;) {
        for (size_t i = r->pos; i + 1 < r->len; i++) {
            if (r->buf[i] == '\r' && r->buf[i + 1] == '\n') {
                size_t len = i - r->pos < n - 1 ? i - r->pos : n - 1;
                memcpy(out, r->buf + r->pos, len);
                out[len] = 0;
                r->pos = i + 2;
                return true;
            }
        }
        if (rd_fill(r) <= 0) return false;
    }
}

static bool rd_bytes(Reader *r, unsigned char *out, size_t n) {
    size_t got = 0;
    while (got < n) {
        if (r->pos < r->len) {
            size_t k = r->len - r->pos < n - got ? r->len - r->pos : n - got;
            memcpy(out + got, r->buf + r->pos, k);
            r->pos += k;
            got += k;
        } else if (rd_fill(r) <= 0) return false;
    }
    return true;
}

// The game gzips its bigger uploads (the town, above all). The answers in this folder want the message
// itself, so a gzipped body is unpacked here. One that cannot be unpacked counts as empty: a damaged
// town must not replace the one on the memory card.
// Its last four bytes say how big it was. So there is just the memory it takes (a big town: 2.7 MB, when hardly any is left), and
// all of it is unpacked in one go. Whatever doesn't look the way the game does it goes the long way below.
static bool unpack_at_once(HttpRequest *q) {
    enum { HEAD = 10, TAIL = 8 };
    if (q->body_len <= HEAD + TAIL || q->body[3]) return false;              // (names and the like in the header)
    uint32_t sum, size;
    memcpy(&sum, q->body + q->body_len - TAIL, 4);
    memcpy(&size, q->body + q->body_len - 4, 4);
    if (!size || size > MAX_BODY) return false;
    unsigned char *out = heap_take(size);
    struct libdeflate_decompressor *d = out ? libdeflate_alloc_decompressor() : NULL;
    const bool ok = d && libdeflate_deflate_decompress(d, q->body + HEAD, q->body_len - HEAD - TAIL, out, size, NULL) == LIBDEFLATE_SUCCESS &&
                    crc32(crc32(0, NULL, 0), out, size) == sum;
    if (d) libdeflate_free_decompressor(d);
    if (!ok) { heap_give(out); return false; }
    heap_give(q->body);
    q->body = out;
    q->body_len = size;
    return true;
}
void http_unpack_body(HttpRequest *q) {
    if (q->body_len < 3 || q->body[0] != 0x1f || q->body[1] != 0x8b || q->body[2] != Z_DEFLATED) return;
    if (unpack_at_once(q)) return;
    z_stream z;
    memset(&z, 0, sizeof z);
    size_t cap = q->body_len * 4 + 1024, len = 0;
    unsigned char *out = heap_take(cap);
    int r = out ? inflateInit2(&z, 16 + MAX_WBITS) : Z_MEM_ERROR;   // 16: with gzip's header
    if (r == Z_OK) {
        z.next_in = q->body;
        z.avail_in = (uInt)q->body_len;
        do {
            if (len == cap) {
                unsigned char *more = cap < MAX_BODY ? heap_take(cap * 2) : NULL;
                if (!more) { r = Z_MEM_ERROR; break; }
                memcpy(more, out, len);
                heap_give(out);
                out = more;
                cap *= 2;
            }
            z.next_out = out + len;
            z.avail_out = (uInt)(cap - len);
            r = inflate(&z, Z_NO_FLUSH);
            len = cap - z.avail_out;
        } while (r == Z_OK);
        inflateEnd(&z);
    }
    if (r != Z_STREAM_END) {
        LOGW("server", "%s %s: the gzipped body cannot be unpacked (%d)", q->method, q->path, r);
        len = 0;
    }
    heap_give(q->body);
    q->body = out;
    q->body_len = len;
}

void http_set_bytes(HttpResponse *res, int status, const char *ct, const void *data, size_t n) {
    res->status = status;
    snprintf(res->content_type, sizeof res->content_type, "%s", ct ? ct : "application/octet-stream");
    heap_give(res->body);
    res->body = heap_take(n ? n : 1);
    if (!res->body) { LOGE("server", "no memory for an answer of %zu bytes", n); res->status = 500; n = 0; }
    if (n) memcpy(res->body, data, n);
    res->body_len = n;
}
bool http_set_file(HttpResponse *res, const char *path, const char *ct) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    if (n < 0) return false;
    res->status = 200;
    snprintf(res->content_type, sizeof res->content_type, "%s", ct ? ct : "application/octet-stream");
    snprintf(res->file, sizeof res->file, "%s", path);
    res->body_len = (size_t)n;
    return true;
}

void http_set_text(HttpResponse *res, int status, const char *ct, const char *text) { http_set_bytes(res, status, ct, text, strlen(text)); }

static const char *reason(int s) {
    switch (s) {
    case 200: return "OK";
    case 204: return "No Content";
    case 302: return "Found";
    case 400: return "Bad Request";
    case 403: return "Forbidden";
    case 404: return "Not Found";
    case 409: return "Conflict";
    default: return s >= 500 ? "Server Error" : "Status";
    }
}

static bool read_request(Reader *r, HttpRequest *q) {
    char line[2048];
    memset(q, 0, sizeof *q);
    do { if (!rd_line(r, line, sizeof line)) return false; } while (!line[0]);   // skip stray empty lines
    char target[1600] = "";
    if (sscanf(line, "%7s %1599s", q->method, target) != 2) return false;
    char *qm = strchr(target, '?');
    if (qm) { *qm = 0; snprintf(q->query, sizeof q->query, "%s", qm + 1); }
    // an absolute target ("http://host/path") keeps only its path
    const char *path = target;
    if (!strncmp(path, "http://", 7)) { path = strchr(path + 7, '/'); if (!path) path = "/"; }
    snprintf(q->path, sizeof q->path, "%s", path);
    size_t hl = 0;
    long clen = -1;
    bool chunked = false;
    while (rd_line(r, line, sizeof line) && line[0]) {
        size_t l = strlen(line);
        if (hl + l + 3 < sizeof q->headers) { memcpy(q->headers + hl, line, l); hl += l; memcpy(q->headers + hl, "\r\n", 3); hl += 2; }
        if (!strncasecmp(line, "Content-Length:", 15)) clen = atol(line + 15);
        if (!strncasecmp(line, "Transfer-Encoding:", 18) && strstr(line, "chunked")) chunked = true;
        if (!strncasecmp(line, "Host:", 5)) { const char *v = line + 5; while (*v == ' ') v++; snprintf(q->host, sizeof q->host, "%s", v); }
        if (!strncasecmp(line, "Content-Type:", 13)) { const char *v = line + 13; while (*v == ' ') v++; snprintf(q->content_type, sizeof q->content_type, "%s", v); }
    }
    if (chunked) {
        size_t cap = 0;
        for (;;) {
            if (!rd_line(r, line, sizeof line)) return false;
            size_t n = strtoul(line, NULL, 16);
            if (!n) { rd_line(r, line, sizeof line); break; }
            if (q->body_len + n > cap) {
                cap = (q->body_len + n) * 2;
                unsigned char *more = heap_take(cap);
                if (!more) return false;
                if (q->body_len) memcpy(more, q->body, q->body_len);
                heap_give(q->body);
                q->body = more;
            }
            if (!rd_bytes(r, q->body + q->body_len, n)) return false;
            q->body_len += n;
            rd_line(r, line, sizeof line);
        }
    } else if (clen > 0) {
        if (clen > (long)MAX_BODY) return false;
        q->body = heap_take((size_t)clen);
        if (!q->body || !rd_bytes(r, q->body, (size_t)clen)) return false;
        q->body_len = (size_t)clen;
    }
    return true;
}

static bool send_response(VConn *c, const HttpResponse *s) {
    char head[1024];
    int n = snprintf(head, sizeof head, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %lu\r\n%sConnection: keep-alive\r\n\r\n",
                     s->status, reason(s->status), s->content_type[0] ? s->content_type : "application/octet-stream",
                     (unsigned long)s->body_len, s->extra_headers);
    if (vconn_write(c, head, (size_t)n) < 0) return false;
    if (s->file[0]) {                             // in 64 KB pieces: a package can be bigger than free memory
        FILE *f = fopen(s->file, "rb");
        if (!f) return false;
        unsigned char *piece = malloc(64 * 1024);
        size_t left = s->body_len;
        bool ok = true;
        while (ok && left) {
            size_t k = fread(piece, 1, left < 65536 ? left : 65536, f);
            if (!k) { ok = false; break; }
            ok = vconn_write(c, piece, k) >= 0;
            left -= k;
        }
        fclose(f);
        free(piece);
        return ok;
    }
    return !s->body_len || vconn_write(c, s->body, s->body_len) >= 0;
}

void http_serve(VConn *c, HttpHandler handler, void *user) {
    Reader *r = calloc(1, sizeof *r);
    r->c = c;
    HttpRequest *q = malloc(sizeof *q);
    for (;;) {
        if (!read_request(r, q)) { heap_give(q->body); break; }
        HttpResponse s;
        memset(&s, 0, sizeof s);
        s.status = 404;
        http_unpack_body(q);
        handler(q, &s, user);
        // The log names the call, never its query (it can hold tokens and ids)
        LOGI("server", "%s %s%s -> %d (%lu bytes in, %lu out)", q->method, q->host, q->path, s.status,
             (unsigned long)q->body_len, (unsigned long)s.body_len);
        bool ok = send_response(c, &s);
        heap_give(s.body);
        heap_give(q->body);
        if (!ok) break;
    }
    free(q);
    free(r);
    vconn_close(c);
}
