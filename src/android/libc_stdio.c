// stdio and Android's log.
//
// FILE pointers: what the game reads from its own folder is ours (readfile.c); other files it opens are the host's own
// FILE objects, passed through unchanged.
// stdin/stdout/stderr are different: Android code reaches them as &__sF[0..2], an array of three
// 84-byte FILE structures inside libc. We give the game a fake array of that size and recognise those
// three addresses; what the game writes to stdout/stderr goes to our log, line by line.
#include "bionic.h"
#include "readfile.h"
#include "savefiles.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../core/fmt.h"
#include <errno.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#define BIONIC_FILE_SIZE 84
static unsigned char g_sF[3 * BIONIC_FILE_SIZE] __attribute__((aligned(8)));

// 0 = stdin, 1 = stdout, 2 = stderr, -1 = a real (host) FILE
static int std_index(const FILE *f) {
    const unsigned char *p = (const unsigned char *)f;
    if (p >= g_sF && p < g_sF + sizeof g_sF) return (int)((p - g_sF) / BIONIC_FILE_SIZE);
    return -1;
}

// ---- stdout / stderr -> log -----------------------------------------------------------------------
static pthread_mutex_t g_std_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_std_line[2][512];
static size_t g_std_len[2];

static void std_put(int idx, const char *s, size_t n) {
    int k = idx == 2 ? 1 : 0;
    pthread_mutex_lock(&g_std_mtx);
    for (size_t i = 0; i < n; i++) {
        char c = s[i];
        if (c == '\n' || g_std_len[k] >= sizeof g_std_line[k] - 1) {
            g_std_line[k][g_std_len[k]] = 0;
            log_write(k ? LOG_WARN : LOG_INFO, k ? "stderr" : "stdout", "%s", g_std_line[k]);
            g_std_len[k] = 0;
            if (c == '\n') continue;
        }
        g_std_line[k][g_std_len[k]++] = c;
    }
    pthread_mutex_unlock(&g_std_mtx);
}

#define FIX(fmt) char fixbuf_[1024]; fmt = fmt_printf(fmt, fixbuf_, sizeof fixbuf_)

static int std_vprintf(int idx, const char *fmt, va_list ap) {
    char buf[1024];
    FIX(fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    if (n > 0) std_put(idx, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1);
    return n;
}

// ---- opening and closing ---------------------------------------------------------------------------
static pthread_mutex_t g_opens_mtx = PTHREAD_MUTEX_INITIALIZER;
static unsigned g_opens;
static char g_opened_last[160] = "none";

static void note_open(const char *path) {
    size_t n = strlen(path);
    pthread_mutex_lock(&g_opens_mtx);
    g_opens++;
    snprintf(g_opened_last, sizeof g_opened_last, "%s", n < sizeof g_opened_last ? path : path + n - sizeof g_opened_last + 1);
    pthread_mutex_unlock(&g_opens_mtx);
}
unsigned bionic_file_opens(char *last, size_t n) {
    pthread_mutex_lock(&g_opens_mtx);
    unsigned k = g_opens;
    snprintf(last, n, "%s", g_opened_last);
    pthread_mutex_unlock(&g_opens_mtx);
    return k;
}

static FILE *bx_fopen(const char *path, const char *mode) {
    char host[512];
    bionic_path(path, host, sizeof host);
    const bool reads = mode[0] == 'r' && !strchr(mode, '+'), own = sf_is(host);
    FILE *f = reads && g_known_files.open ? g_known_files.open(host) : NULL;
    if (!reads && !own) bionic_file_changed(host);
    if (!f && own) f = sf_open(host, mode);
    else if (!f && reads && strstr(host, "/app/files/")) f = rf_open(host);
    else if (!f) {
        uint64_t begun = work_begin();
        f = fopen(host, mode);
        work_end(WORK_FILES, begun, 0);
        work_file(host);
    }
    if (!f) {
        bionic_errno_from_host_now();
        if (reads && g_known_files.open_failed) g_known_files.open_failed(host);
        LOGD("file", "fopen %s (%s) failed: %d", path, mode, errno);
    } else {
        LOGD("file", "fopen %s (%s)", path, mode);
        note_open(path);
    }
    return f;
}

static FILE *bx_fdopen(int fd, const char *mode) {
    if (net_is_socket_fd(fd)) { LOGW("file", "fdopen on a socket is not supported"); bionic_set_errno(B_EINVAL); return NULL; }
    FILE *f = fdopen(fd, mode);
    if (!f) bionic_errno_from_host_now();
    return f;
}

static int bx_fclose(FILE *f) {
    if (std_index(f) >= 0) return 0;
    int r;
    if (sf_close(f, &r)) { if (r) bionic_errno_from_host_now(); return r; }
    if (rf_is(f)) return rf_close(f);
    uint64_t begun = work_begin();               // (what was written goes to the card now)
    r = fclose(f);
    work_end(WORK_FILES, begun, 0);
    return r;
}

// ---- reading and writing ------------------------------------------------------------------------------
static size_t bx_fwrite(const void *p, size_t sz, size_t n, FILE *f) {
    int i = std_index(f);
    if (i >= 0) { std_put(i, p, sz * n); return n; }
    if (rf_is(f)) return sz ? rf_write(f, p, sz * n) / sz : 0;
    size_t r = fwrite(p, sz, n, f);
    if (r < n) bionic_errno_from_host_now();
    return r;
}
static size_t bx_fread(void *p, size_t sz, size_t n, FILE *f) {
    if (std_index(f) >= 0 || !sz) return 0;
    return rf_is(f) ? rf_read(f, p, sz * n) / sz : fread(p, sz, n, f);
}
static int bx_fputs(const char *s, FILE *f) {
    int i = std_index(f);
    if (i >= 0) { std_put(i, s, strlen(s)); return 1; }
    if (rf_is(f)) return rf_write(f, s, strlen(s)) == strlen(s) ? 1 : EOF;
    return fputs(s, f);
}
static int bx_fputc(int c, FILE *f) {
    int i = std_index(f);
    char ch = (char)c;
    if (i >= 0) { std_put(i, &ch, 1); return c & 0xff; }
    if (rf_is(f)) return rf_write(f, &ch, 1) == 1 ? c & 0xff : EOF;
    return fputc(c, f);
}
static int bx_fgetc(FILE *f) { return std_index(f) >= 0 ? EOF : rf_is(f) ? rf_getc(f) : fgetc(f); }
static char *bx_fgets(char *s, int n, FILE *f) { return std_index(f) >= 0 ? NULL : rf_is(f) ? rf_gets(f, s, n) : fgets(s, n, f); }
static int bx_ungetc(int c, FILE *f) { return std_index(f) >= 0 ? EOF : rf_is(f) ? rf_ungetc(c, f) : ungetc(c, f); }

static int bx_vasprintf(char **out, const char *fmt, va_list ap) {
    FIX(fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    if (n < 0) { *out = NULL; return -1; }
    *out = malloc((size_t)n + 1);
    if (!*out) return -1;
    return vsnprintf(*out, (size_t)n + 1, fmt, ap);
}
static int bx_vfprintf(FILE *f, const char *fmt, va_list ap) {
    int i = std_index(f);
    if (i >= 0) return std_vprintf(i, fmt, ap);
    if (rf_is(f)) {
        char *text = NULL;
        const int n = bx_vasprintf(&text, fmt, ap);
        const bool ok = n >= 0 && rf_write(f, text, (size_t)n) == (size_t)n;
        free(text);
        return ok ? n : -1;
    }
    FIX(fmt);
    return vfprintf(f, fmt, ap);
}
static int bx_fprintf(FILE *f, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = bx_vfprintf(f, fmt, ap);
    va_end(ap);
    return r;
}
static int bx_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = std_vprintf(1, fmt, ap);
    va_end(ap);
    return r;
}
static void bx_perror(const char *s) {
    LOGW("stderr", "%s: error %d", s ? s : "", *bionic_errno_ptr());
}

// ---- position and state --------------------------------------------------------------------------------
static int bx_fseek(FILE *f, long off, int whence) { return std_index(f) >= 0 ? -1 : rf_is(f) ? rf_seek(f, off, whence) : fseek(f, off, whence); }
static long bx_ftell(FILE *f) { return std_index(f) >= 0 ? -1 : rf_is(f) ? rf_tell(f) : ftell(f); }
static void bx_rewind(FILE *f) { if (rf_is(f)) { rf_seek(f, 0, SEEK_SET); rf_clear(f); } else if (std_index(f) < 0) rewind(f); }
static int bx_feof(FILE *f) { return std_index(f) >= 0 ? 0 : rf_is(f) ? rf_eof(f) : feof(f); }
static int bx_ferror(FILE *f) { return std_index(f) >= 0 ? 0 : rf_is(f) ? rf_error(f) : ferror(f); }
static void bx_clearerr(FILE *f) { if (rf_is(f)) rf_clear(f); else if (std_index(f) < 0) clearerr(f); }
static int bx_fflush(FILE *f) {
    if (!f) return fflush(NULL);
    return std_index(f) >= 0 || rf_is(f) ? 0 : fflush(f);
}
static int bx_fileno(FILE *f) {
    int i = std_index(f);
    if (rf_is(f)) { LOGW("file", "the game wants the number of a file it reads: it has none"); return -1; }
    return i >= 0 ? i : fileno(f);
}
static void bx_setbuf(FILE *f, char *buf) { if (std_index(f) < 0 && !rf_is(f)) setbuf(f, buf); }
static int bx_setvbuf(FILE *f, char *buf, int mode, size_t size) {
    if (std_index(f) >= 0 || rf_is(f)) return 0;
    // Android: _IOFBF 0, _IOLBF 1, _IONBF 2
    int m = mode == 2 ? _IONBF : mode == 1 ? _IOLBF : _IOFBF;
    return setvbuf(f, buf, m, size);
}

// ---- formatting into memory --------------------------------------------------------------------------
static int bx_asprintf(char **out, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = bx_vasprintf(out, fmt, ap);
    va_end(ap);
    return r;
}
static int bx_vsnprintf_chk(char *buf, size_t maxlen, int flags, size_t buflen, const char *fmt, va_list ap) {
    (void)flags;
    if (maxlen > buflen) { LOGE("libc", "vsnprintf: buffer overflow detected"); log_flush(); abort(); }
    FIX(fmt);
    return vsnprintf(buf, maxlen, fmt, ap);
}

static int bx_vsnprintf(char *buf, size_t n, const char *fmt, va_list ap) { FIX(fmt); return vsnprintf(buf, n, fmt, ap); }
static int bx_snprintf(char *buf, size_t n, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = bx_vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}
static int bx_sprintf(char *buf, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    FIX(fmt);
    int r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}
static int bx_vsscanf(const char *s, const char *fmt, va_list ap) { return fmt_vsscanf(s, fmt, ap); }
static int bx_sscanf(const char *s, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = fmt_vsscanf(s, fmt, ap);
    va_end(ap);
    return r;
}

// ---- Android's log (liblog) -----------------------------------------------------------------------------
// Android priorities: 2 verbose, 3 debug, 4 info, 5 warn, 6 error, 7 fatal
static int log_level_from_android(int prio) {
    return prio <= 3 ? LOG_DEBUG : prio == 4 ? LOG_INFO : prio == 5 ? LOG_WARN : LOG_ERROR;
}
// The game's own lines (Android's log) are always kept, also its verbose and debug ones: they name its states
// and errors ("Too Many Download Retries", ErrorState ... in the PC port's logs), which is what a report needs.
// After 20000 of them the verbose and debug ones stop, so a long session cannot fill the memory card.
static int g_game_lines;
void (*bionic_game_log)(const char *line);
static int bx_android_log_vprint(int prio, const char *tag, const char *fmt, va_list ap) {
    char buf[1024];
    FIX(fmt);
    int n = vsnprintf(buf, sizeof buf, fmt, ap);
    while (n > 0 && n < (int)sizeof buf && buf[n - 1] == '\n') buf[--n] = 0;
    int level = log_level_from_android(prio);
    if (level < LOG_INFO) {
        if (g_game_lines > 20000) return n;
        if (++g_game_lines == 20000) LOGI("game", "(the game's verbose lines stop here: 20000 written)");
        level = LOG_INFO;
    }
    log_write(level, tag ? tag : "game", "%.400s", buf);
    if (bionic_game_log) bionic_game_log(buf);
    return n;
}
static int bx_android_log_print(int prio, const char *tag, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = bx_android_log_vprint(prio, tag, fmt, ap);
    va_end(ap);
    return r;
}
static int bx_android_log_write(int prio, const char *tag, const char *msg) {
    return bx_android_log_print(prio, tag, "%s", msg ? msg : "");
}

const SymEntry g_bionic_stdio_syms[] = {
    SYM_AS("__sF", g_sF),
    SYM_AS("fopen", bx_fopen), SYM_AS("fdopen", bx_fdopen), SYM_AS("fclose", bx_fclose),
    SYM_AS("fwrite", bx_fwrite), SYM_AS("fread", bx_fread), SYM_AS("fputs", bx_fputs), SYM_AS("fputc", bx_fputc),
    SYM_AS("fgetc", bx_fgetc), SYM_AS("getc", bx_fgetc), SYM_AS("fgets", bx_fgets), SYM_AS("ungetc", bx_ungetc),
    SYM_AS("vfprintf", bx_vfprintf), SYM_AS("fprintf", bx_fprintf), SYM_AS("printf", bx_printf),
    SYM_AS("perror", bx_perror),
    SYM_AS("fseek", bx_fseek), SYM_AS("fseeko", bx_fseek), SYM_AS("ftell", bx_ftell), SYM_AS("ftello", bx_ftell),
    SYM_AS("rewind", bx_rewind), SYM_AS("feof", bx_feof), SYM_AS("ferror", bx_ferror), SYM_AS("clearerr", bx_clearerr),
    SYM_AS("fflush", bx_fflush), SYM_AS("fileno", bx_fileno), SYM_AS("setbuf", bx_setbuf), SYM_AS("setvbuf", bx_setvbuf),
    SYM_AS("snprintf", bx_snprintf), SYM_AS("sprintf", bx_sprintf), SYM_AS("vsnprintf", bx_vsnprintf),
    SYM_AS("sscanf", bx_sscanf), SYM_AS("vsscanf", bx_vsscanf),
    SYM_AS("asprintf", bx_asprintf), SYM_AS("vasprintf", bx_vasprintf), SYM_AS("__vsnprintf_chk", bx_vsnprintf_chk),
    SYM_AS("__android_log_print", bx_android_log_print), SYM_AS("__android_log_vprint", bx_android_log_vprint),
    SYM_AS("__android_log_write", bx_android_log_write),
    SYM_END
};
