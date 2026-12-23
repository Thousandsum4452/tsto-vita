#pragma once
// A small HTTP/1.1 server for the game's connections (src/android/vnet.h hands them over).
// One request at a time per connection, keep-alive, Content-Length or chunked bodies.
#include "../android/vnet.h"
#include <stdbool.h>
#include <stddef.h>

typedef struct {
    char method[8];
    char path[512];              // without the query
    char query[1024];            // after '?', without it
    char host[128];
    char content_type[96];
    char headers[4096];          // all header lines, as received
    unsigned char *body;
    size_t body_len;
} HttpRequest;

typedef struct {
    int status;                  // 200, 404, ...
    char content_type[96];
    char extra_headers[512];     // more "Name: value\r\n" lines
    unsigned char *body;         // malloc'd; freed after sending
    size_t body_len;
    char file[512];              // or: a file sent in pieces (big content packages), host path
} HttpResponse;

// Fills res for req. host/port: where the game connected.
typedef void (*HttpHandler)(const HttpRequest *req, HttpResponse *res, void *user);

void http_serve(VConn *c, HttpHandler handler, void *user);   // until the game closes the connection
void http_unpack_body(HttpRequest *req);                       // a gzipped body, unpacked (http_serve does it)
void http_set_text(HttpResponse *res, int status, const char *content_type, const char *text);
void http_set_bytes(HttpResponse *res, int status, const char *content_type, const void *data, size_t n);
bool http_set_file(HttpResponse *res, const char *host_path, const char *content_type);   // false if missing
