// Memory, strings, characters, sorting and random numbers.
// Most of these behave the same in every C library and go straight to the host's. Stand-ins exist
// where Android differs: the ARM EABI helpers (__aeabi_*), the "fortified" *_chk versions, the
// character table _ctype_, and errno numbers.
#include "bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include <ctype.h>
#include <errno.h>
#include <inttypes.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <strings.h>
#include <wchar.h>
#include <wctype.h>

// ---- ARM EABI helpers (note the argument order of __aeabi_memset: dest, n, c) ---------------------
// The game's XML reader asks 13 million times whether a text begins with "<!--" and the like. Nearly always the first letter says no.
static int bx_strncmp(const char *a, const char *b, size_t n) {
    for (; n; n--, a++, b++) if (*a != *b || !*a) return (int)(unsigned char)*a - (int)(unsigned char)*b;
    return 0;
}

static void ae_memclr(void *d, size_t n) { memset(d, 0, n); }
static void ae_memcpy(void *d, const void *s, size_t n) { memcpy(d, s, n); }
static void ae_memmove(void *d, const void *s, size_t n) { memmove(d, s, n); }
static void ae_memset(void *d, size_t n, int c) { memset(d, c, n); }

// ---- fortified versions: check the size the compiler knew, then do the work ----------------------
static void chk_fail(const char *what) {
    LOGE("libc", "%s: buffer overflow detected", what);
    log_flush();
    abort();
}
static void *bx_memcpy_chk(void *d, const void *s, size_t n, size_t dlen) {
    if (n > dlen) chk_fail("memcpy");
    return memcpy(d, s, n);
}
static void *bx_memmove_chk(void *d, const void *s, size_t n, size_t dlen) {
    if (n > dlen) chk_fail("memmove");
    return memmove(d, s, n);
}
static char *bx_strcat_chk(char *d, const char *s, size_t dlen) {
    // In every save the game makes a text of 4,096 noughts and ones, one after the other, and looks for the end of it each time: eight million steps, twice. Its end is remembered
    // here. (A new text begins with an empty one, and all that is added to one of this size comes through here.)
    enum { FLAGS = 4097 };
    static char *text;
    static size_t end;
    if (dlen == FLAGS && *s && !s[1] && work_is_main_thread()) {
        if (d != text || !*d || end + 1 >= FLAGS || d[end]) { text = d; end = strlen(d); }
        if (end + 2 > dlen) chk_fail("strcat");
        d[end++] = *s;
        d[end] = 0;
        return d;
    }
    if (strlen(d) + strlen(s) + 1 > dlen) chk_fail("strcat");
    return strcat(d, s);
}
static char *bx_strcpy_chk(char *d, const char *s, size_t dlen) {
    if (strlen(s) + 1 > dlen) chk_fail("strcpy");
    return strcpy(d, s);
}
static char *bx_strchr_chk(const char *s, int c, size_t slen) {
    (void)slen;
    return strchr(s, c);
}
static size_t bx_strlen_chk(const char *s, size_t slen) {
    size_t n = strlen(s);
    if (slen != (size_t)-1 && n >= slen) chk_fail("strlen");
    return n;
}

// ---- strings -------------------------------------------------------------------------------------
static void *bx_memrchr(const void *s, int c, size_t n) {
    const unsigned char *p = (const unsigned char *)s + n;
    while (n--) if (*--p == (unsigned char)c) return (void *)p;
    return NULL;
}

// Android's basename() never changes its argument and returns a buffer of its own.
static char *bx_basename(const char *path) {
    static char buf[256];
    if (!path || !*path) return strcpy(buf, ".");
    size_t end = strlen(path);
    while (end > 1 && path[end - 1] == '/') end--;
    size_t start = end;
    while (start > 0 && path[start - 1] != '/') start--;
    size_t len = end - start;
    if (len >= sizeof buf) len = sizeof buf - 1;
    memcpy(buf, path + start, len);
    buf[len] = 0;
    return buf;
}

static char *bx_strerror(int android_errno) {
    static const struct { int e; const char *s; } names[] = {
        {0, "Success"}, {B_EPERM, "Operation not permitted"}, {B_ENOENT, "No such file or directory"},
        {B_EINTR, "Interrupted system call"}, {B_EIO, "I/O error"}, {B_EBADF, "Bad file descriptor"},
        {B_EAGAIN, "Try again"}, {B_ENOMEM, "Out of memory"}, {B_EACCES, "Permission denied"},
        {B_EEXIST, "File exists"}, {B_ENOTDIR, "Not a directory"}, {B_EISDIR, "Is a directory"},
        {B_EINVAL, "Invalid argument"}, {B_ENOSPC, "No space left on device"}, {B_EPIPE, "Broken pipe"},
        {B_ERANGE, "Math result not representable"}, {B_ENOSYS, "Function not implemented"},
        {B_ENOTEMPTY, "Directory not empty"}, {B_ECONNRESET, "Connection reset by peer"},
        {B_ENOTCONN, "Transport endpoint is not connected"}, {B_ETIMEDOUT, "Connection timed out"},
        {B_ECONNREFUSED, "Connection refused"}, {B_EINPROGRESS, "Operation now in progress"},
    };
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++)
        if (names[i].e == android_errno) return (char *)names[i].s;
    static char buf[32];
    snprintf(buf, sizeof buf, "Unknown error %d", android_errno);
    return buf;
}

static int bx_strerror_r(int e, char *buf, size_t n) {
    if (!n) return B_ERANGE;
    snprintf(buf, n, "%s", bx_strerror(e));
    return 0;
}

// The strto* family sets errno (ERANGE) through our errno, not the host's.
#define STRTO_WRAP(name, type, call)                                     \
    static type bx_##name(const char *s, char **end, int base) {         \
        errno = 0;                                                       \
        type v = call(s, end, base);                                     \
        if (errno) bionic_errno_from_host_now();                         \
        return v;                                                        \
    }
STRTO_WRAP(strtol, long, strtol)
STRTO_WRAP(strtoul, unsigned long, strtoul)
STRTO_WRAP(strtoll, long long, strtoll)
STRTO_WRAP(strtoull, unsigned long long, strtoull)
STRTO_WRAP(strtoimax, intmax_t, strtoimax)
STRTO_WRAP(strtoumax, uintmax_t, strtoumax)

// ---- characters ----------------------------------------------------------------------------------
// Android's _ctype_ is a pointer to a table of 1 + 256 flag bytes (OpenBSD layout); NDK macros
// such as isdigit() read (_ctype_ + 1)[c] directly.
enum { CT_U = 0x01, CT_L = 0x02, CT_N = 0x04, CT_S = 0x08, CT_P = 0x10, CT_C = 0x20, CT_X = 0x40, CT_B = 0x80 };
static char g_ctype_table[1 + 256];
static const char *g_ctype_ptr = g_ctype_table;

static void ctype_init(void) {
    for (int c = 0; c < 128; c++) {
        int f = 0;
        if (c >= 'A' && c <= 'Z') f |= CT_U;
        if (c >= 'a' && c <= 'z') f |= CT_L;
        if (c >= '0' && c <= '9') f |= CT_N;
        if (c == ' ' || (c >= '\t' && c <= '\r')) f |= CT_S;
        if (c > ' ' && c < 127 && !(f & (CT_U | CT_L | CT_N))) f |= CT_P;
        if (c < ' ' || c == 127) f |= CT_C;
        if ((c >= 'A' && c <= 'F') || (c >= 'a' && c <= 'f')) f |= CT_X;
        if (c == ' ' || c == '\t') f |= CT_B;
        g_ctype_table[1 + c] = (char)f;
    }
}

// Character tests in the "C" locale, the same on every host.
static int bx_isascii(int c) { return (unsigned)c < 128; }
static int bx_isprint(int c) { return c >= 32 && c < 127; }
static int bx_isspace(int c) { return c == ' ' || (c >= '\t' && c <= '\r'); }
static int bx_tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }

// ---- random numbers (Android's rand() and random() share one generator) --------------------------
static uint32_t g_rand_state = 1;
static int bx_rand(void) {
    g_rand_state = g_rand_state * 1103515245u + 12345u;
    return (int)((g_rand_state >> 1) & 0x7fffffff);
}
static void bx_srand(unsigned s) { g_rand_state = s; }
static void bx_srand48(long s) { g_rand_state = (uint32_t)s; }
static long bx_random(void) { return bx_rand(); }

// ---- table ----------------------------------------------------------------------------------------
const SymEntry g_bionic_string_syms[] = {
    SYM_AS("__aeabi_memclr", ae_memclr), SYM_AS("__aeabi_memclr4", ae_memclr), SYM_AS("__aeabi_memclr8", ae_memclr),
    SYM_AS("__aeabi_memcpy", ae_memcpy), SYM_AS("__aeabi_memcpy4", ae_memcpy), SYM_AS("__aeabi_memcpy8", ae_memcpy),
    SYM_AS("__aeabi_memmove", ae_memmove), SYM_AS("__aeabi_memmove4", ae_memmove), SYM_AS("__aeabi_memmove8", ae_memmove),
    SYM_AS("__aeabi_memset", ae_memset), SYM_AS("__aeabi_memset4", ae_memset), SYM_AS("__aeabi_memset8", ae_memset),
    SYM_AS("__memcpy_chk", bx_memcpy_chk), SYM_AS("__memmove_chk", bx_memmove_chk),
    SYM_AS("__strcat_chk", bx_strcat_chk), SYM_AS("__strcpy_chk", bx_strcpy_chk),
    SYM_AS("__strchr_chk", bx_strchr_chk), SYM_AS("__strlen_chk", bx_strlen_chk),
    SYM(memchr), SYM(memcmp), SYM(memcpy), SYM(memmove), SYM(memset), SYM_AS("memrchr", bx_memrchr),
    SYM(strcasecmp), SYM(strcat), SYM(strchr), SYM(strcmp), SYM(strcoll), SYM(strcpy), SYM(strcspn), SYM(strdup),
    SYM(strlen), SYM(strncasecmp), SYM_AS("strncmp", bx_strncmp), SYM(strncpy), SYM(strpbrk), SYM(strrchr), SYM(strspn),
    SYM(strstr), SYM(strtok_r), SYM(strxfrm),
    SYM_AS("strerror", bx_strerror), SYM_AS("strerror_r", bx_strerror_r), SYM_AS("basename", bx_basename),
    SYM_AS("strtol", bx_strtol), SYM_AS("strtoul", bx_strtoul), SYM_AS("strtoll", bx_strtoll),
    SYM_AS("strtoull", bx_strtoull), SYM_AS("strtoimax", bx_strtoimax), SYM_AS("strtoumax", bx_strtoumax),
    SYM(atoi), SYM(atol), SYM(atoll),
    SYM_AS("_ctype_", &g_ctype_ptr),
    SYM_AS("isascii", bx_isascii), SYM_AS("isprint", bx_isprint), SYM_AS("isspace", bx_isspace),
    SYM_AS("tolower", bx_tolower),
    SYM(iswalpha), SYM(iswcntrl), SYM(iswdigit), SYM(iswlower), SYM(iswprint), SYM(iswpunct), SYM(iswspace),
    SYM(iswupper), SYM(iswxdigit), SYM(towlower), SYM(towupper),
    SYM(btowc), SYM(wctob), SYM(mbrlen), SYM(wcscoll), SYM(wcslen), SYM(wcsxfrm),
    SYM(qsort), SYM_AS("rand", bx_rand), SYM_AS("srand", bx_srand), SYM_AS("srand48", bx_srand48),
    SYM_AS("random", bx_random),
    SYM_END
};

void bionic_string_init(void) { ctype_init(); }
