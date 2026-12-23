#pragma once
// The other end of the game's connections (see libc_net.c).
// The built-in server registers a handler; each time the game connects somewhere, accepts() decides
// whether anyone answers (no: the game sees "connection refused", as when offline), and serve() then
// runs on a new thread with the server's end of that connection. serve() must call vconn_close().
#include <stdbool.h>
#include <stddef.h>

typedef struct VConn VConn;

typedef struct {
    bool (*accepts)(const char *host, int port, void *user);   // NULL: accept everything
    void (*serve)(VConn *c, void *user);
    void *user;
} VnetHandler;

void vnet_set_handler(const VnetHandler *h);

// Blocking reads/writes on the server's end.
// vconn_read: bytes read; 0 when the game closed its end; -1 on timeout (timeout_ms < 0: wait forever).
int vconn_read(VConn *c, void *buf, size_t n, int timeout_ms);
int vconn_write(VConn *c, const void *buf, size_t n);      // n, or -1 if the game closed its end
void vconn_close(VConn *c);
