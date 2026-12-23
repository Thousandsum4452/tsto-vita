// The process: exit and crashes, signals, system information, environment, users, random bytes,
// the stack protector, atexit, setjmp, fnmatch, regex, and the dynamic linker (dlopen & co).
#include "bionic.h"
#include "../core/log.h"
#include "../loader/so_loader.h"
#include "../platform/platform.h"
#include <stdlib.h>
#include <string.h>

// ---- exit and crashes --------------------------------------------------------------------------------
static void bx_exit(int code) {
    LOGI("sys", "game called exit(%d)", code);
    log_flush();
    plat_exit(code);
}
static void bx_abort(void) {
    LOGE("sys", "game called abort()");
    log_flush();
    plat_exit(134);
}
static void bx_assert2(const char *file, int line, const char *func, const char *expr) {
    LOGE("sys", "assertion failed: %s (%s:%d, %s)", expr, file, line, func);
    bx_abort();
}

uintptr_t g_bionic_stack_guard;
static void bx_stack_chk_fail(void) {
    LOGE("sys", "stack corruption detected (stack protector)");
    bx_abort();
}

// Functions registered by the game's libraries to run at unload. The game is never unloaded while
// running, so they are only counted.
static int g_atexit_count;
static int bx_cxa_atexit(void (*fn)(void *), void *arg, void *dso) { (void)fn; (void)arg; (void)dso; g_atexit_count++; return 0; }
static void bx_cxa_finalize(void *dso) { (void)dso; }

// ---- signals: there are none here; succeed and do nothing ------------------------------------------------
static int bx_sigaction(int sig, const void *act, void *old) {
    (void)act;
    if (old) memset(old, 0, 16);                 // Android's struct sigaction (32-bit) is 16 bytes
    LOGD("sys", "sigaction(%d) ignored", sig);
    return 0;
}
static uintptr_t bx_bsd_signal(int sig, uintptr_t handler) { (void)handler; LOGD("sys", "signal(%d) ignored", sig); return 0; }
static int bx_sigemptyset(uint32_t *set) { *set = 0; return 0; }
static int bx_sigaddset(uint32_t *set, int sig) {
    if (sig < 1 || sig > 32) { bionic_set_errno(B_EINVAL); return -1; }
    *set |= 1u << (sig - 1);
    return 0;
}
static int bx_sigprocmask(int how, const uint32_t *set, uint32_t *old) { (void)how; (void)set; if (old) *old = 0; return 0; }
static int bx_raise(int sig) {
    LOGW("sys", "raise(%d)", sig);
    if (sig == 6) bx_abort();                     // SIGABRT
    return 0;
}

// ---- processes: there is only this one ------------------------------------------------------------------
#define OUR_PID 4242
#define OUR_UID 10123
static int bx_getpid(void) { return OUR_PID; }
static int bx_gettid(void) { return (int)(plat_thread_id() & 0x7fffffff); }
static unsigned bx_getuid(void) { return OUR_UID; }
static int bx_kill(int pid, int sig) {
    LOGW("sys", "kill(%d, %d)", pid, sig);
    if (pid == OUR_PID && (sig == 6 || sig == 9 || sig == 15)) bx_abort();
    return 0;
}
static int bx_fork(void) { LOGW("sys", "fork() not supported"); bionic_set_errno(B_EAGAIN); return -1; }
static int bx_execl(const char *path, ...) { LOGW("sys", "execl(%s) not supported", path); bionic_set_errno(B_ENOSYS); return -1; }
static int bx_waitpid(int pid, int *status, int opt) { (void)pid; (void)status; (void)opt; bionic_set_errno(10 /* ECHILD */); return -1; }

static long bx_syscall(long n, long a, long b, long c) {
    switch (n) {
    case 20: return OUR_PID;                     // getpid
    case 224: return bx_gettid();                // gettid
    case 384:                                    // getrandom(buf, len, flags)
        plat_random((void *)(uintptr_t)a, (size_t)b);
        return b;
    default:
        LOGW("sys", "syscall(%ld, %#lx, %#lx, %#lx) not supported", n, a, b, c);
        bionic_set_errno(B_ENOSYS);
        return -1;
    }
}

// ---- system information ------------------------------------------------------------------------------
static long bx_sysconf(int name) {
    switch (name) {
    case 0x0027: return 4096;                    // _SC_PAGESIZE
    case 0x0006: return 100;                     // _SC_CLK_TCK
    case 0x0060: case 0x0061: return 3;          // processors (the Vita gives games 3 cores)
    case 0x0062: return (256 * 1024 * 1024) / 4096;   // _SC_PHYS_PAGES
    case 0x0063: return (128 * 1024 * 1024) / 4096;   // _SC_AVPHYS_PAGES
    case 0x0000: return 131072;                  // _SC_ARG_MAX
    case 0x0007: return 1024;                    // _SC_OPEN_MAX
    default:
        LOGW("sys", "sysconf(%#x) unknown", name);
        bionic_set_errno(B_EINVAL);
        return -1;
    }
}
static int bx_getpagesize(void) { return 4096; }

static int bx_uname(char *u) {                   // 6 fields of 65 bytes
    static const char *f[6] = {"Linux", "localhost", "3.18.0", "#1 SMP PREEMPT", "armv7l", "localdomain"};
    memset(u, 0, 6 * 65);
    for (int i = 0; i < 6; i++) snprintf(u + i * 65, 65, "%s", f[i]);
    return 0;
}
static int bx_gethostname(char *buf, size_t n) { snprintf(buf, n, "localhost"); return 0; }

static char *bx_getenv(const char *name) {
    static const struct { const char *k, *v; } env[] = {
        {"ANDROID_DATA", "/data"}, {"ANDROID_ROOT", "/system"}, {"EXTERNAL_STORAGE", "/sdcard"},
        {"TMPDIR", "/data/local/tmp"},
        // The game's OpenSSL learns the CPU's features from this before it tries instructions out and
        // catches the faults (which needs signals, and there are none here). The Vita's Cortex-A9 has
        // NEON (bit 0) and nothing newer: without this it runs an ARMv8 instruction and crashes.
        {"OPENSSL_armcap", "1"},
    };
    for (size_t i = 0; i < sizeof env / sizeof env[0]; i++)
        if (!strcmp(env[i].k, name)) return (char *)env[i].v;
    return NULL;
}

// Android's struct passwd (32-bit): name, passwd, uid, gid, dir, shell
typedef struct { char *pw_name, *pw_passwd; uint32_t pw_uid, pw_gid; char *pw_dir, *pw_shell; } BPasswd;
static int bx_getpwuid_r(unsigned uid, BPasswd *pw, char *buf, size_t n, BPasswd **res) {
    const char *name = "u0_a123", *dir = "/", *shell = "/system/bin/sh";
    size_t need = strlen(name) + strlen(dir) + strlen(shell) + 3;
    if (n < need) { *res = NULL; return B_ERANGE; }
    char *p = buf;
    pw->pw_name = strcpy(p, name); p += strlen(name) + 1;
    pw->pw_dir = strcpy(p, dir); p += strlen(dir) + 1;
    pw->pw_shell = strcpy(p, shell);
    pw->pw_passwd = NULL;
    pw->pw_uid = pw->pw_gid = uid;
    *res = pw;
    return 0;
}

static int bx_getentropy(void *buf, size_t n) {
    if (n > 256) { bionic_set_errno(5 /* EIO */); return -1; }
    plat_random(buf, n);
    return 0;
}

// ---- fnmatch (shell wildcards: * ? [set]) -----------------------------------------------------------
#define B_FNM_NOMATCH 1
static int fnm(const char *p, const char *s) {
    for (; *p; p++, s++) {
        if (*p == '*') {
            while (p[1] == '*') p++;
            if (!p[1]) return 0;
            for (; *s; s++) if (!fnm(p + 1, s)) return 0;
            return B_FNM_NOMATCH;
        }
        if (!*s) return B_FNM_NOMATCH;
        if (*p == '?') continue;
        if (*p == '[') {
            const char *q = p + 1;
            bool neg = (*q == '!' || *q == '^');
            if (neg) q++;
            bool hit = false;
            for (bool first = true; *q && (first || *q != ']'); q++, first = false) {
                if (q[1] == '-' && q[2] && q[2] != ']') { if (*s >= q[0] && *s <= q[2]) hit = true; q += 2; }
                else if (*q == *s) hit = true;
            }
            if (*q != ']') { if (*s != '[') return B_FNM_NOMATCH; continue; }   // no closing ]: literal
            if (hit == neg) return B_FNM_NOMATCH;
            p = q;
            continue;
        }
        if (*p == '\\' && p[1]) p++;
        if (*p != *s) return B_FNM_NOMATCH;
    }
    return *s ? B_FNM_NOMATCH : 0;
}
static int bx_fnmatch(const char *pattern, const char *s, int flags) {
    if (flags) LOGD("sys", "fnmatch flags %#x ignored", flags);
    return fnm(pattern, s);
}

// ---- setjmp (setjmp.S) ---------------------------------------------------------------------------------
extern int bx_setjmp(void *), bx_sigsetjmp(void *, int);
extern void bx_longjmp(void *, int), bx_siglongjmp(void *, int);

const SymEntry g_bionic_sys_syms[] = {
    SYM_AS("exit", bx_exit), SYM_AS("_exit", bx_exit), SYM_AS("abort", bx_abort), SYM_AS("__assert2", bx_assert2),
    SYM_AS("__stack_chk_guard", &g_bionic_stack_guard), SYM_AS("__stack_chk_fail", bx_stack_chk_fail),
    SYM_AS("__cxa_atexit", bx_cxa_atexit), SYM_AS("__cxa_finalize", bx_cxa_finalize),
    SYM_AS("sigaction", bx_sigaction), SYM_AS("bsd_signal", bx_bsd_signal), SYM_AS("sigemptyset", bx_sigemptyset),
    SYM_AS("sigaddset", bx_sigaddset), SYM_AS("sigprocmask", bx_sigprocmask), SYM_AS("raise", bx_raise),
    SYM_AS("getpid", bx_getpid), SYM_AS("gettid", bx_gettid), SYM_AS("getuid", bx_getuid), SYM_AS("geteuid", bx_getuid),
    SYM_AS("getgid", bx_getuid), SYM_AS("getegid", bx_getuid), SYM_AS("kill", bx_kill), SYM_AS("fork", bx_fork),
    SYM_AS("execl", bx_execl), SYM_AS("waitpid", bx_waitpid), SYM_AS("syscall", bx_syscall),
    SYM_AS("sysconf", bx_sysconf), SYM_AS("getpagesize", bx_getpagesize), SYM_AS("uname", bx_uname),
    SYM_AS("gethostname", bx_gethostname), SYM_AS("getenv", bx_getenv), SYM_AS("getpwuid_r", bx_getpwuid_r),
    SYM_AS("getentropy", bx_getentropy), SYM_AS("fnmatch", bx_fnmatch),
    SYM_AS("setjmp", bx_setjmp), SYM_AS("sigsetjmp", bx_sigsetjmp), SYM_AS("longjmp", bx_longjmp),
    SYM_AS("siglongjmp", bx_siglongjmp),
    SYM_END
};

// ---- the dynamic linker ----------------------------------------------------------------------------------
// Handles: a loaded game library is its SoModule; Android's own libraries (GLES, EGL, libc, ...)
// share one "system" handle whose symbols are our stand-ins.
#define SYSTEM_HANDLE ((void *)0x5157)
static char g_dlerr[256];
static bool g_dlerr_set;

static void *bx_dlopen(const char *name, int flags) {
    (void)flags;
    if (!name) return SYSTEM_HANDLE;
    const char *base = strrchr(name, '/');
    base = base ? base + 1 : name;
    for (const SoModule *m = so_modules(); m; m = m->next)
        if (!strcmp(m->name, base)) { LOGD("dl", "dlopen(%s) -> loaded library", name); return (void *)m; }
    static const char *system_libs[] = {"libc.so", "libm.so", "libdl.so", "liblog.so", "libz.so", "libEGL.so",
        "libGLESv1_CM.so", "libGLESv2.so", "libGLESv3.so", "libOpenSLES.so", "libandroid.so", "libjnigraphics.so",
        "libOpenMAXAL.so", "libstdc++.so", NULL};
    for (int i = 0; system_libs[i]; i++)
        if (!strcmp(base, system_libs[i])) { LOGD("dl", "dlopen(%s) -> system", name); return SYSTEM_HANDLE; }
    LOGW("dl", "dlopen(%s): no such library", name);
    snprintf(g_dlerr, sizeof g_dlerr, "library \"%s\" not found", name);
    g_dlerr_set = true;
    return NULL;
}
static void *bx_dlsym(void *h, const char *name) {
    void *p = NULL;
    if (h == SYSTEM_HANDLE || h == NULL || h == (void *)-1 || h == (void *)-2) {   // incl. RTLD_DEFAULT/NEXT
        p = sym_lookup(name);
        if (!p) p = so_symbol_any(name);
    } else {
        p = so_symbol((const SoModule *)h, name);
    }
    if (!p) {
        LOGW("dl", "dlsym(%s): not found", name);
        snprintf(g_dlerr, sizeof g_dlerr, "undefined symbol: %s", name);
        g_dlerr_set = true;
    }
    return p;
}
static int bx_dlclose(void *h) { (void)h; return 0; }
static char *bx_dlerror(void) {
    if (!g_dlerr_set) return NULL;
    g_dlerr_set = false;
    return g_dlerr;
}
typedef struct { const char *dli_fname; void *dli_fbase; const char *dli_sname; void *dli_saddr; } BDlInfo;
static int bx_dladdr(const void *addr, BDlInfo *info) {
    const SoModule *m = so_module_at((uintptr_t)addr);
    if (!m) return 0;
    info->dli_fname = m->name;
    info->dli_fbase = (void *)m->base;
    info->dli_sname = NULL;
    info->dli_saddr = NULL;
    return 1;
}
// For C++ exceptions: the unwinder asks where the unwind table of the library holding pc is.
static uintptr_t bx_find_exidx(uintptr_t pc, int *count) {
    const SoModule *m = so_module_at(pc);
    if (!m || !m->exidx) { *count = 0; return 0; }
    *count = (int)m->exidx_count;
    return m->exidx;
}

const SymEntry g_bionic_dl_syms[] = {
    SYM_AS("dlopen", bx_dlopen), SYM_AS("dlsym", bx_dlsym), SYM_AS("dlclose", bx_dlclose), SYM_AS("dlerror", bx_dlerror),
    SYM_AS("dladdr", bx_dladdr), SYM_AS("dl_unwind_find_exidx", bx_find_exidx),
    SYM_AS("__gnu_Unwind_Find_exidx", bx_find_exidx),
    SYM_END
};
