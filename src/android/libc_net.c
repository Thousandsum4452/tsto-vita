// Networking, entirely inside the app.
// The game believes it talks to the Internet. Every socket it makes is ours: a name lookup gives a
// made-up address (10.77.x.y) that remembers the name, and connect() hands the other end of the
// connection to the built-in server (see vnet.h) on a thread of its own. Nothing leaves the Vita.
// Pipes and socketpairs use the same byte channels.
#include "bionic.h"
#include "vnet.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define NSOCK (1024 - BIONIC_SOCK_FD_BASE)
#define CHAN_CAP (64 * 1024)                     // two for each connection, and they stay open: with 256 KB they were 1.5 MB of the game's heap

// Android's numbers
enum { B_AF_UNIX = 1, B_AF_INET = 2, B_AF_INET6 = 10 };
enum { B_SOCK_STREAM = 1, B_SOCK_DGRAM = 2, B_SOCK_NONBLOCK = 0x800, B_O_NONBLOCK = 0x800 };
enum { B_MSG_PEEK = 2, B_MSG_DONTWAIT = 0x40 };
enum { B_POLLIN = 1, B_POLLOUT = 4, B_POLLERR = 8, B_POLLHUP = 0x10, B_POLLNVAL = 0x20 };

typedef struct { uint16_t sin_family, sin_port; uint32_t sin_addr; uint8_t zero[8]; } BSockaddrIn;

// ---- byte channels --------------------------------------------------------------------------------
typedef struct Chan {
    uint8_t *buf;
    size_t head, len;
    bool wclosed, rclosed;                       // writer / reader end closed
} Chan;

static pthread_mutex_t g_net = PTHREAD_MUTEX_INITIALIZER;   // guards everything in this file
static pthread_cond_t g_net_cv = PTHREAD_COND_INITIALIZER;  // broadcast on every change

static Chan *chan_new(void) {
    Chan *c = calloc(1, sizeof *c);
    c->buf = malloc(CHAN_CAP);
    return c;
}
static void chan_maybe_free(Chan *c) {
    if (c && c->wclosed && c->rclosed) { free(c->buf); free(c); }
}
static size_t chan_take(Chan *c, void *dst, size_t n, bool peek) {
    size_t k = n < c->len ? n : c->len;
    const size_t first = k < CHAN_CAP - c->head ? k : CHAN_CAP - c->head;     // (up to the end of the buffer, then from its beginning)
    memcpy(dst, c->buf + c->head, first);
    memcpy((uint8_t *)dst + first, c->buf, k - first);
    if (!peek) { c->head = (c->head + k) % CHAN_CAP; c->len -= k; }
    return k;
}
static size_t chan_put(Chan *c, const void *src, size_t n) {
    size_t k = CHAN_CAP - c->len < n ? CHAN_CAP - c->len : n;
    const size_t at = (c->head + c->len) % CHAN_CAP, first = k < CHAN_CAP - at ? k : CHAN_CAP - at;
    memcpy(c->buf + at, src, first);
    memcpy(c->buf, (const uint8_t *)src + first, k - first);
    c->len += k;
    return k;
}

static void deadline_after(struct timespec *ts, int ms) {
    clock_gettime(CLOCK_REALTIME, ts);
    ts->tv_sec += ms / 1000;
    ts->tv_nsec += (long)(ms % 1000) * 1000000L;
    if (ts->tv_nsec >= 1000000000L) { ts->tv_sec++; ts->tv_nsec -= 1000000000L; }
}
// Waits for a change; false once the deadline has passed (ms < 0: no deadline).
static bool net_wait(const struct timespec *deadline) {
    if (!deadline) { pthread_cond_wait(&g_net_cv, &g_net); return true; }
    return pthread_cond_timedwait(&g_net_cv, &g_net, deadline) == 0;
}

// ---- the game's sockets ------------------------------------------------------------------------------
typedef enum { K_FREE, K_STREAM, K_DGRAM, K_PIPE_R, K_PIPE_W } Kind;
typedef struct {
    Kind kind;
    bool nonblock, connected;
    Chan *rx, *tx;                               // what we read / what we write
    uint32_t peer_ip;                            // host byte order
    uint16_t peer_port;
} Sock;
static Sock g_socks[NSOCK];

bool net_is_socket_fd(int fd) { return fd >= BIONIC_SOCK_FD_BASE && fd < 1024; }

static Sock *sock_get(int fd) {                  // call with g_net held
    if (!net_is_socket_fd(fd)) return NULL;
    Sock *s = &g_socks[fd - BIONIC_SOCK_FD_BASE];
    return s->kind == K_FREE ? NULL : s;
}
static int sock_alloc(Kind k) {                  // call with g_net held; -1 if full
    for (int i = 0; i < NSOCK; i++) {
        if (g_socks[i].kind == K_FREE) {
            memset(&g_socks[i], 0, sizeof g_socks[i]);
            g_socks[i].kind = k;
            return BIONIC_SOCK_FD_BASE + i;
        }
    }
    return -1;
}

// ---- name table: made-up addresses 10.77.x.y <-> host names ----------------------------------------
#define NNAMES 256
static char g_names[NNAMES][128];
static int g_nnames;

static uint32_t name_to_ip(const char *name) {   // call with g_net held
    for (int i = 0; i < g_nnames; i++)
        if (!strcmp(g_names[i], name)) return 0x0A4D0000u | (uint32_t)(i + 1);
    if (g_nnames >= NNAMES) return 0;
    snprintf(g_names[g_nnames], sizeof g_names[0], "%s", name);
    g_nnames++;
    return 0x0A4D0000u | (uint32_t)g_nnames;
}
static const char *ip_to_name(uint32_t ip) {
    if ((ip & 0xFFFF0000u) == 0x0A4D0000u) {
        int i = (int)(ip & 0xFFFF) - 1;
        if (i >= 0 && i < g_nnames) return g_names[i];
    }
    return NULL;
}
static bool parse_ipv4(const char *s, uint32_t *out) {
    unsigned a, b, c, d;
    char tail;
    if (sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &tail) != 4 || a > 255 || b > 255 || c > 255 || d > 255) return false;
    *out = (a << 24) | (b << 16) | (c << 8) | d;
    return true;
}
static uint32_t be32(uint32_t v) { return __builtin_bswap32(v); }
static uint16_t be16(uint16_t v) { return __builtin_bswap16(v); }

// ---- the server side (vnet.h) ---------------------------------------------------------------------------
struct VConn { Chan *rx, *tx; char host[128]; int port; };
static VnetHandler g_handler;

void vnet_set_handler(const VnetHandler *h) {
    pthread_mutex_lock(&g_net);
    g_handler = *h;
    pthread_mutex_unlock(&g_net);
}

int vconn_read(VConn *c, void *buf, size_t n, int timeout_ms) {
    struct timespec dl;
    if (timeout_ms >= 0) deadline_after(&dl, timeout_ms);
    pthread_mutex_lock(&g_net);
    for (;;) {
        if (c->rx->len) {
            size_t k = chan_take(c->rx, buf, n, false);
            pthread_cond_broadcast(&g_net_cv);
            pthread_mutex_unlock(&g_net);
            return (int)k;
        }
        if (c->rx->wclosed) { pthread_mutex_unlock(&g_net); return 0; }
        if (!net_wait(timeout_ms >= 0 ? &dl : NULL)) { pthread_mutex_unlock(&g_net); return -1; }
    }
}
int vconn_write(VConn *c, const void *buf, size_t n) {
    size_t done = 0;
    pthread_mutex_lock(&g_net);
    while (done < n) {
        if (c->tx->rclosed) break;               // the game closed its socket
        size_t k = chan_put(c->tx, (const uint8_t *)buf + done, n - done);
        done += k;
        pthread_cond_broadcast(&g_net_cv);
        if (!k) net_wait(NULL);
    }
    pthread_mutex_unlock(&g_net);
    return done == n ? (int)n : -1;
}
void vconn_close(VConn *c) {
    pthread_mutex_lock(&g_net);
    c->rx->rclosed = true;
    c->tx->wclosed = true;
    chan_maybe_free(c->rx);
    chan_maybe_free(c->tx);
    pthread_cond_broadcast(&g_net_cv);
    pthread_mutex_unlock(&g_net);
    free(c);
}

static void *serve_thread(void *p) {
    plat_thread_is(THREAD_HELPS);
    VConn *c = p;
    g_handler.serve(c, g_handler.user);
    return NULL;
}

// ---- socket calls ------------------------------------------------------------------------------------------
static int net_fail(int android_errno) { bionic_set_errno(android_errno); return -1; }

static int bx_socket(int domain, int type, int proto) {
    (void)proto;
    int base = type & 0xf;
    if (domain != B_AF_INET && domain != B_AF_INET6 && domain != B_AF_UNIX) return net_fail(B_EAFNOSUPPORT);
    pthread_mutex_lock(&g_net);
    int fd = sock_alloc(base == B_SOCK_DGRAM ? K_DGRAM : K_STREAM);
    if (fd >= 0) g_socks[fd - BIONIC_SOCK_FD_BASE].nonblock = (type & B_SOCK_NONBLOCK) != 0;
    pthread_mutex_unlock(&g_net);
    if (fd < 0) return net_fail(24 /* EMFILE */);
    LOGD("net", "socket(%d, %d) -> %d", domain, base, fd);
    return fd;
}

static int bx_connect(int fd, const BSockaddrIn *sa, unsigned len) {
    (void)len;
    if (!sa || sa->sin_family != B_AF_INET) {
        LOGW("net", "connect: only IPv4 addresses are supported (family %d)", sa ? sa->sin_family : -1);
        return net_fail(B_EAFNOSUPPORT);
    }
    uint32_t ip = be32(sa->sin_addr);
    int port = be16(sa->sin_port);
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    if (!s || s->kind != K_STREAM) { pthread_mutex_unlock(&g_net); return net_fail(B_ENOTSOCK); }
    if (s->connected) { pthread_mutex_unlock(&g_net); return net_fail(B_EISCONN); }
    const char *name = ip_to_name(ip);
    char host[128];
    if (name) snprintf(host, sizeof host, "%s", name);
    else snprintf(host, sizeof host, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    bool ok = g_handler.serve && (!g_handler.accepts || g_handler.accepts(host, port, g_handler.user));
    if (!ok) {
        pthread_mutex_unlock(&g_net);
        LOGW("net", "connect %s:%d refused: the built-in server does not answer this address (offline)", host, port);
        return net_fail(B_ECONNREFUSED);
    }
    VConn *c = calloc(1, sizeof *c);
    s->rx = chan_new();
    s->tx = chan_new();
    c->rx = s->tx;
    c->tx = s->rx;
    snprintf(c->host, sizeof c->host, "%s", host);
    c->port = port;
    s->connected = true;
    s->peer_ip = ip;
    s->peer_port = (uint16_t)port;
    pthread_mutex_unlock(&g_net);
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 256 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, serve_thread, c) != 0) LOGE("net", "could not start a server thread");
    pthread_attr_destroy(&a);
    LOGI("net", "connect %s:%d -> built-in server (fd %d)", host, port, fd);
    return 0;
}

static int sock_recv(int fd, void *buf, size_t n, int flags) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    if (!s || !s->rx) { pthread_mutex_unlock(&g_net); return net_fail(s ? B_ENOTCONN : B_EBADF); }
    for (;;) {
        if (s->rx->len) {
            size_t k = chan_take(s->rx, buf, n, (flags & B_MSG_PEEK) != 0);
            pthread_cond_broadcast(&g_net_cv);
            pthread_mutex_unlock(&g_net);
            return (int)k;
        }
        if (s->rx->wclosed) { pthread_mutex_unlock(&g_net); return 0; }
        if (s->nonblock || (flags & B_MSG_DONTWAIT)) { pthread_mutex_unlock(&g_net); return net_fail(B_EAGAIN); }
        net_wait(NULL);
        s = sock_get(fd);
        if (!s) { pthread_mutex_unlock(&g_net); return net_fail(B_EBADF); }
    }
}
static int sock_send(int fd, const void *buf, size_t n, int flags) {
    size_t done = 0;
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    if (!s || !s->tx) { pthread_mutex_unlock(&g_net); return net_fail(s ? B_ENOTCONN : B_EBADF); }
    while (done < n) {
        if (s->tx->rclosed) { pthread_mutex_unlock(&g_net); return done ? (int)done : net_fail(B_EPIPE); }
        size_t k = chan_put(s->tx, (const uint8_t *)buf + done, n - done);
        done += k;
        pthread_cond_broadcast(&g_net_cv);
        if (k) continue;
        if (s->nonblock || (flags & B_MSG_DONTWAIT)) break;
        net_wait(NULL);
        s = sock_get(fd);
        if (!s) { pthread_mutex_unlock(&g_net); return net_fail(B_EBADF); }
    }
    pthread_mutex_unlock(&g_net);
    return done ? (int)done : net_fail(B_EAGAIN);
}

int net_read(int fd, void *buf, size_t n) { return sock_recv(fd, buf, n, 0); }
int net_write(int fd, const void *buf, size_t n) { return sock_send(fd, buf, n, 0); }
static int bx_recv(int fd, void *buf, size_t n, int flags) { return sock_recv(fd, buf, n, flags); }
static int bx_send(int fd, const void *buf, size_t n, int flags) { return sock_send(fd, buf, n, flags); }

static int bx_sendto(int fd, const void *buf, size_t n, int flags, const void *to, unsigned tolen) {
    (void)tolen;
    if (!to) return sock_send(fd, buf, n, flags);
    LOGD("net", "sendto (datagram) dropped: %zu bytes", n);
    return (int)n;                               // datagrams go nowhere: offline
}
static int bx_recvfrom(int fd, void *buf, size_t n, int flags, void *from, unsigned *fromlen) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    Kind k = s ? s->kind : K_FREE;
    pthread_mutex_unlock(&g_net);
    if (k == K_DGRAM) return net_fail(B_EAGAIN);
    if (from && fromlen) *fromlen = 0;
    return sock_recv(fd, buf, n, flags);
}

int net_close(int fd) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    if (!s) { pthread_mutex_unlock(&g_net); return net_fail(B_EBADF); }
    if (s->rx) { s->rx->rclosed = true; chan_maybe_free(s->rx); }
    if (s->tx) { s->tx->wclosed = true; chan_maybe_free(s->tx); }
    s->kind = K_FREE;
    pthread_cond_broadcast(&g_net_cv);
    pthread_mutex_unlock(&g_net);
    LOGD("net", "close %d", fd);
    return 0;
}

static int bx_shutdown(int fd, int how) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    if (!s) { pthread_mutex_unlock(&g_net); return net_fail(B_EBADF); }
    if ((how == 1 || how == 2) && s->tx && !s->tx->wclosed) { s->tx->wclosed = true; }
    if ((how == 0 || how == 2) && s->rx && !s->rx->rclosed) { s->rx->rclosed = true; }
    pthread_cond_broadcast(&g_net_cv);
    pthread_mutex_unlock(&g_net);
    return 0;
}

int net_fcntl(int fd, int cmd, int arg) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    int r = 0;
    if (!s) r = net_fail(B_EBADF);
    else if (cmd == 3) r = 2 | (s->nonblock ? B_O_NONBLOCK : 0);              // F_GETFL
    else if (cmd == 4) s->nonblock = (arg & B_O_NONBLOCK) != 0;                // F_SETFL
    pthread_mutex_unlock(&g_net);
    return r;
}
int net_ioctl(int fd, int req, void *arg) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    int r = 0;
    if (!s) r = net_fail(B_EBADF);
    else if (req == 0x5421) s->nonblock = *(int *)arg != 0;                    // FIONBIO
    else if (req == 0x541B) *(int *)arg = s->rx ? (int)s->rx->len : 0;         // FIONREAD
    else { LOGW("net", "ioctl %#x on a socket not supported", req); r = net_fail(B_EINVAL); }
    pthread_mutex_unlock(&g_net);
    return r;
}

static int bx_getsockopt(int fd, int level, int opt, void *val, unsigned *len) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    pthread_mutex_unlock(&g_net);
    if (!s) return net_fail(B_EBADF);
    int v = 0;
    if (level == 1 && (opt == 7 || opt == 8)) v = CHAN_CAP;   // SO_SNDBUF / SO_RCVBUF
    else if (level == 1 && opt == 3) v = s->kind == K_DGRAM ? B_SOCK_DGRAM : B_SOCK_STREAM;   // SO_TYPE
    if (val && len && *len >= sizeof v) { memcpy(val, &v, sizeof v); *len = sizeof v; }
    return 0;                                    // SO_ERROR and the rest: 0
}
static int bx_setsockopt(int fd, int level, int opt, const void *val, unsigned len) {
    (void)level; (void)opt; (void)val; (void)len;
    return net_is_socket_fd(fd) ? 0 : net_fail(B_ENOTSOCK);
}
static void fill_sockaddr(void *out, unsigned *len, uint32_t ip, uint16_t port) {
    BSockaddrIn sa = { .sin_family = B_AF_INET, .sin_port = be16(port), .sin_addr = be32(ip) };
    if (out && len) { memcpy(out, &sa, *len < sizeof sa ? *len : sizeof sa); *len = sizeof sa; }
}
static int bx_getpeername(int fd, void *sa, unsigned *len) {
    pthread_mutex_lock(&g_net);
    Sock *s = sock_get(fd);
    uint32_t ip = s ? s->peer_ip : 0;
    uint16_t port = s ? s->peer_port : 0;
    bool conn = s && s->connected;
    pthread_mutex_unlock(&g_net);
    if (!s) return net_fail(B_EBADF);
    if (!conn) return net_fail(B_ENOTCONN);
    fill_sockaddr(sa, len, ip, port);
    return 0;
}
static int bx_getsockname(int fd, void *sa, unsigned *len) {
    if (!net_is_socket_fd(fd)) return net_fail(B_ENOTSOCK);
    fill_sockaddr(sa, len, 0x0A000002u, (uint16_t)(40000 + fd));   // 10.0.0.2
    return 0;
}
static int bx_bind(int fd, const void *sa, unsigned len) { (void)sa; (void)len; return net_is_socket_fd(fd) ? 0 : net_fail(B_ENOTSOCK); }
static int bx_listen(int fd, int backlog) { (void)backlog; LOGW("net", "listen(%d): incoming connections are not supported", fd); return 0; }
static int bx_accept(int fd, void *sa, unsigned *len) { (void)sa; (void)len; LOGW("net", "accept(%d): nothing will ever connect", fd); return net_fail(B_EAGAIN); }

// ---- pipes and socketpairs -------------------------------------------------------------------------------
static int bx_pipe(int fds[2]) {
    pthread_mutex_lock(&g_net);
    int r = sock_alloc(K_PIPE_R);
    int w = r >= 0 ? sock_alloc(K_PIPE_W) : -1;
    if (w < 0) {
        if (r >= 0) g_socks[r - BIONIC_SOCK_FD_BASE].kind = K_FREE;
        pthread_mutex_unlock(&g_net);
        return net_fail(24 /* EMFILE */);
    }
    Chan *c = chan_new();
    g_socks[r - BIONIC_SOCK_FD_BASE].rx = c;
    g_socks[w - BIONIC_SOCK_FD_BASE].tx = c;
    c->wclosed = false;
    pthread_mutex_unlock(&g_net);
    fds[0] = r;
    fds[1] = w;
    return 0;
}
static int bx_socketpair(int domain, int type, int proto, int sv[2]) {
    (void)domain; (void)proto;
    pthread_mutex_lock(&g_net);
    int a = sock_alloc(K_STREAM);
    int b = a >= 0 ? sock_alloc(K_STREAM) : -1;
    if (b < 0) {
        if (a >= 0) g_socks[a - BIONIC_SOCK_FD_BASE].kind = K_FREE;
        pthread_mutex_unlock(&g_net);
        return net_fail(24);
    }
    Sock *sa = &g_socks[a - BIONIC_SOCK_FD_BASE], *sb = &g_socks[b - BIONIC_SOCK_FD_BASE];
    sa->rx = sb->tx = chan_new();
    sa->tx = sb->rx = chan_new();
    sa->connected = sb->connected = true;
    sa->nonblock = sb->nonblock = (type & B_SOCK_NONBLOCK) != 0;
    pthread_mutex_unlock(&g_net);
    sv[0] = a;
    sv[1] = b;
    return 0;
}

// ---- waiting on several fds ---------------------------------------------------------------------------------
static int fd_events(int fd, int want) {        // call with g_net held
    if (!net_is_socket_fd(fd)) return want & (B_POLLIN | B_POLLOUT);   // files are always ready
    Sock *s = sock_get(fd);
    if (!s) return B_POLLNVAL;
    int ev = 0;
    if (s->rx && (s->rx->len || s->rx->wclosed)) ev |= B_POLLIN;
    if (s->rx && s->rx->wclosed && !s->rx->len) ev |= B_POLLHUP;
    if (s->tx && (s->tx->len < CHAN_CAP || s->tx->rclosed)) ev |= B_POLLOUT;
    if (s->tx && s->tx->rclosed) ev |= B_POLLERR;
    if (s->kind == K_DGRAM) ev |= B_POLLOUT;
    return ev & (want | B_POLLHUP | B_POLLERR | B_POLLNVAL);
}

typedef struct { int fd; short events, revents; } BPollfd;
static int bx_poll(BPollfd *fds, unsigned n, int timeout_ms) {
    struct timespec dl;
    if (timeout_ms > 0) deadline_after(&dl, timeout_ms);
    pthread_mutex_lock(&g_net);
    for (;;) {
        int ready = 0;
        for (unsigned i = 0; i < n; i++) {
            fds[i].revents = fds[i].fd < 0 ? 0 : (short)fd_events(fds[i].fd, fds[i].events);
            if (fds[i].revents) ready++;
        }
        if (ready || timeout_ms == 0) { pthread_mutex_unlock(&g_net); return ready; }
        if (!net_wait(timeout_ms > 0 ? &dl : NULL)) { pthread_mutex_unlock(&g_net); return 0; }
    }
}

typedef struct { uint32_t bits[32]; } BFdSet;  // 1024 bits
typedef struct { int32_t tv_sec, tv_usec; } BTimeval;
static bool fdset_has(const BFdSet *s, int fd) { return s && (s->bits[fd / 32] >> (fd % 32)) & 1; }
static void fdset_put(BFdSet *s, int fd) { s->bits[fd / 32] |= 1u << (fd % 32); }

static int bx_select(int nfds, BFdSet *r, BFdSet *w, BFdSet *e, BTimeval *tv) {
    BFdSet in_r = r ? *r : (BFdSet){{0}}, in_w = w ? *w : (BFdSet){{0}};
    int timeout_ms = tv ? tv->tv_sec * 1000 + tv->tv_usec / 1000 : -1;
    struct timespec dl;
    if (timeout_ms > 0) deadline_after(&dl, timeout_ms);
    if (nfds > 1024) nfds = 1024;
    pthread_mutex_lock(&g_net);
    for (;;) {
        int ready = 0;
        if (r) memset(r, 0, sizeof *r);
        if (w) memset(w, 0, sizeof *w);
        if (e) memset(e, 0, sizeof *e);
        for (int fd = 0; fd < nfds; fd++) {
            bool wr = fdset_has(&in_r, fd), ww = fdset_has(&in_w, fd);
            if (!wr && !ww) continue;
            int ev = fd_events(fd, (wr ? B_POLLIN : 0) | (ww ? B_POLLOUT : 0));
            if (wr && (ev & (B_POLLIN | B_POLLHUP | B_POLLERR))) { fdset_put(r, fd); ready++; }
            if (ww && (ev & (B_POLLOUT | B_POLLERR))) { fdset_put(w, fd); ready++; }
        }
        if (ready || timeout_ms == 0) { pthread_mutex_unlock(&g_net); return ready; }
        if (!net_wait(timeout_ms > 0 ? &dl : NULL)) { pthread_mutex_unlock(&g_net); return 0; }
    }
}

// ---- names and addresses -------------------------------------------------------------------------------------
typedef struct BAddrinfo {
    int ai_flags, ai_family, ai_socktype, ai_protocol;
    unsigned ai_addrlen;
    char *ai_canonname;
    BSockaddrIn *ai_addr;
    struct BAddrinfo *ai_next;
} BAddrinfo;
_Static_assert(sizeof(BAddrinfo) == 32, "bionic addrinfo is 32 bytes");

static int bx_getaddrinfo(const char *node, const char *service, const BAddrinfo *hints, BAddrinfo **res) {
    if (hints && hints->ai_family == B_AF_INET6) return 8;      // EAI_NONAME: no IPv6 here
    uint32_t ip = 0x7F000001u;                                   // localhost
    if (node && strcmp(node, "localhost") != 0 && !parse_ipv4(node, &ip)) {
        pthread_mutex_lock(&g_net);
        ip = name_to_ip(node);
        pthread_mutex_unlock(&g_net);
        if (!ip) return 6;                                       // EAI_MEMORY: table full
    }
    int port = 0;
    if (service) {
        if (!strcmp(service, "http")) port = 80;
        else if (!strcmp(service, "https")) port = 443;
        else port = atoi(service);
    }
    struct { BAddrinfo ai; BSockaddrIn sa; } *blk = calloc(1, sizeof *blk);
    blk->sa.sin_family = B_AF_INET;
    blk->sa.sin_port = be16((uint16_t)port);
    blk->sa.sin_addr = be32(ip);
    blk->ai.ai_family = B_AF_INET;
    blk->ai.ai_socktype = hints && hints->ai_socktype ? hints->ai_socktype : B_SOCK_STREAM;
    blk->ai.ai_protocol = hints ? hints->ai_protocol : 0;
    blk->ai.ai_addrlen = sizeof blk->sa;
    blk->ai.ai_addr = &blk->sa;
    *res = &blk->ai;
    LOGD("net", "getaddrinfo %s -> %u.%u.%u.%u", node ? node : "(null)", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    return 0;
}
static void bx_freeaddrinfo(BAddrinfo *ai) {
    while (ai) {                                 // each entry is one block with its address
        BAddrinfo *next = ai->ai_next;
        free(ai);
        ai = next;
    }
}
static const char *bx_gai_strerror(int e) {
    static const char *msg[] = {"Success", "Address family for hostname not supported", "Temporary failure in name resolution",
        "Invalid flags", "Non-recoverable failure in name resolution", "Family not supported", "Memory allocation failure",
        "No address associated with hostname", "Name or service not known", "Service not supported", "Socket type not supported",
        "System error"};
    return (e >= 0 && e < 12) ? msg[e] : "Unknown error";
}

typedef struct { char *h_name; char **h_aliases; int h_addrtype, h_length; char **h_addr_list; } BHostent;
static void *bx_gethostbyname(const char *name) {
    static BHostent he;
    static char hname[128];
    static uint32_t addr;
    static char *addrs[2], *aliases[1];
    uint32_t ip;
    if (!parse_ipv4(name, &ip)) {
        pthread_mutex_lock(&g_net);
        ip = name_to_ip(name);
        pthread_mutex_unlock(&g_net);
    }
    snprintf(hname, sizeof hname, "%s", name);
    addr = be32(ip);
    addrs[0] = (char *)&addr;
    addrs[1] = NULL;
    aliases[0] = NULL;
    he = (BHostent){ hname, aliases, B_AF_INET, 4, addrs };
    return &he;
}
static int bx_getnameinfo(const BSockaddrIn *sa, unsigned salen, char *host, unsigned hostlen, char *serv, unsigned servlen, int flags) {
    (void)salen; (void)flags;
    uint32_t ip = be32(sa->sin_addr);
    if (host && hostlen) snprintf(host, hostlen, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    if (serv && servlen) snprintf(serv, servlen, "%u", be16(sa->sin_port));
    return 0;
}
static const char *bx_inet_ntop(int af, const void *src, char *dst, unsigned size) {
    if (af != B_AF_INET) { bionic_set_errno(B_EAFNOSUPPORT); return NULL; }
    uint32_t ip = be32(*(const uint32_t *)src);
    snprintf(dst, size, "%u.%u.%u.%u", ip >> 24, (ip >> 16) & 255, (ip >> 8) & 255, ip & 255);
    return dst;
}
static int bx_inet_pton(int af, const char *src, void *dst) {
    if (af != B_AF_INET) return 0;
    uint32_t ip;
    if (!parse_ipv4(src, &ip)) return 0;
    *(uint32_t *)dst = be32(ip);
    return 1;
}
static unsigned bx_if_nametoindex(const char *name) { (void)name; return 0; }

const SymEntry g_bionic_net_syms[] = {
    SYM_AS("socket", bx_socket), SYM_AS("connect", bx_connect), SYM_AS("send", bx_send), SYM_AS("recv", bx_recv),
    SYM_AS("sendto", bx_sendto), SYM_AS("recvfrom", bx_recvfrom), SYM_AS("shutdown", bx_shutdown),
    SYM_AS("getsockopt", bx_getsockopt), SYM_AS("setsockopt", bx_setsockopt), SYM_AS("getpeername", bx_getpeername),
    SYM_AS("getsockname", bx_getsockname), SYM_AS("bind", bx_bind), SYM_AS("listen", bx_listen), SYM_AS("accept", bx_accept),
    SYM_AS("pipe", bx_pipe), SYM_AS("socketpair", bx_socketpair), SYM_AS("poll", bx_poll), SYM_AS("select", bx_select),
    SYM_AS("getaddrinfo", bx_getaddrinfo), SYM_AS("freeaddrinfo", bx_freeaddrinfo), SYM_AS("gai_strerror", bx_gai_strerror),
    SYM_AS("gethostbyname", bx_gethostbyname), SYM_AS("getnameinfo", bx_getnameinfo), SYM_AS("inet_ntop", bx_inet_ntop),
    SYM_AS("inet_pton", bx_inet_pton), SYM_AS("if_nametoindex", bx_if_nametoindex),
    SYM_END
};
