// Shared parts of the bionic stand-ins: the game's errno, Android path translation, open() flags,
// and the list of all stand-in tables.
#include "bionic.h"
#include "savefiles.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

// ---- the game's errno ----------------------------------------------------------------------------
// The game reads errno through __errno(), which gives it a per-thread int. Our stand-ins write
// Android's numbers there; the host C library keeps its own errno, with its own numbers.
static pthread_key_t g_errno_key;
static pthread_once_t g_errno_once = PTHREAD_ONCE_INIT;

static void errno_key_init(void) { pthread_key_create(&g_errno_key, free); }

static int *errno_slot(void) {
    pthread_once(&g_errno_once, errno_key_init);
    int *p = pthread_getspecific(g_errno_key);
    if (!p) {
        p = calloc(1, sizeof *p);
        pthread_setspecific(g_errno_key, p);
    }
    return p;
}

int *bionic_errno_ptr(void) { return errno_slot(); }
void bionic_set_errno(int android_errno) { *errno_slot() = android_errno; }

int bionic_errno_from_host(int e) {
    static const struct { int host, android; } map[] = {
        {EPERM, B_EPERM}, {ENOENT, B_ENOENT}, {ESRCH, B_ESRCH}, {EBUSY, B_EBUSY}, {ESPIPE, B_ESPIPE},
        {EDEADLK, B_EDEADLK}, {EINTR, B_EINTR}, {EIO, B_EIO}, {EBADF, B_EBADF},
        {EAGAIN, B_EAGAIN}, {ENOMEM, B_ENOMEM}, {EACCES, B_EACCES}, {EEXIST, B_EEXIST},
        {ENOTDIR, B_ENOTDIR}, {EISDIR, B_EISDIR}, {EINVAL, B_EINVAL}, {ENOSPC, B_ENOSPC},
        {EPIPE, B_EPIPE}, {ERANGE, B_ERANGE}, {ENOSYS, B_ENOSYS}, {ENOTEMPTY, B_ENOTEMPTY},
        {ENOTSOCK, B_ENOTSOCK}, {EOPNOTSUPP, B_EOPNOTSUPP}, {EAFNOSUPPORT, B_EAFNOSUPPORT},
        {EADDRINUSE, B_EADDRINUSE}, {ECONNRESET, B_ECONNRESET}, {EISCONN, B_EISCONN},
        {ENOTCONN, B_ENOTCONN}, {ETIMEDOUT, B_ETIMEDOUT}, {ECONNREFUSED, B_ECONNREFUSED},
        {EALREADY, B_EALREADY}, {EINPROGRESS, B_EINPROGRESS},
    };
    for (size_t i = 0; i < sizeof map / sizeof map[0]; i++)
        if (map[i].host == e) return map[i].android;
    return e ? B_EIO : 0;
}

void bionic_errno_from_host_now(void) { bionic_set_errno(bionic_errno_from_host(errno)); }

// ---- open() flags (Linux ARM numbers -> host) ----------------------------------------------------
int bionic_host_open_flags(int f) {
    int h = 0;
    switch (f & 3) {
    case 0: h = O_RDONLY; break;
    case 1: h = O_WRONLY; break;
    default: h = O_RDWR; break;
    }
    if (f & 0x40) h |= O_CREAT;
    if (f & 0x80) h |= O_EXCL;
    if (f & 0x200) h |= O_TRUNC;
    if (f & 0x400) h |= O_APPEND;
    if (f & 0x800) h |= O_NONBLOCK;
    // O_NOCTTY, O_DIRECTORY, O_NOFOLLOW, O_CLOEXEC, O_LARGEFILE: nothing to do here
    return h;
}

// ---- Android paths -------------------------------------------------------------------------------
// The game only ever sees Android-style paths (we hand it those through Java). Each is matched
// against a table of prefixes, longest first, and moved under our data folder:
//   /data/data/<package>/files/x  ->  <data>/app/files/x
// A path that matches nothing ends up under <data>/root, so nothing escapes our folder.
typedef struct { char android[128]; char host[192]; } PathMap;
static PathMap g_maps[16];
static int g_nmaps;
static char g_cwd[256] = "/";

void bionic_add_path_map(const char *android_prefix, const char *host_dir) {
    if (g_nmaps >= (int)(sizeof g_maps / sizeof g_maps[0])) { LOGE("path", "too many path maps"); return; }
    PathMap *m = &g_maps[g_nmaps++];
    snprintf(m->android, sizeof m->android, "%s", android_prefix);
    snprintf(m->host, sizeof m->host, "%s", host_dir);
    LOGI("path", "%s -> %s", m->android, m->host);
}

const char *bionic_cwd(void) { return g_cwd; }
void bionic_set_cwd(const char *android_path) { snprintf(g_cwd, sizeof g_cwd, "%s", android_path); }

// Makes an absolute path without "." / ".." parts and repeated slashes.
void bionic_normalize(const char *in, char *out, size_t n) {
    char tmp[512];
    if (in[0] == '/') snprintf(tmp, sizeof tmp, "%s", in);
    else snprintf(tmp, sizeof tmp, "%s/%s", g_cwd, in);
    size_t o = 0;
    out[0] = 0;
    const char *p = tmp;
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        size_t len = (size_t)(p - s);
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {   // drop the last part
            while (o > 0 && out[o - 1] != '/') o--;
            if (o > 0) o--;
            out[o] = 0;
            continue;
        }
        if (o + 1 + len + 1 > n) break;
        out[o++] = '/';
        memcpy(out + o, s, len);
        o += len;
        out[o] = 0;
    }
    if (o == 0 && n > 1) { out[0] = '/'; out[1] = 0; }
}

const char *bionic_path(const char *android_path, char *out, size_t n) {
    if (!android_path) { if (n) out[0] = 0; return out; }
    char norm[512];
    bionic_normalize(android_path, norm, sizeof norm);
    const PathMap *best = NULL;
    size_t best_len = 0;
    for (int i = 0; i < g_nmaps; i++) {
        size_t l = strlen(g_maps[i].android);
        if (l > best_len && strncmp(norm, g_maps[i].android, l) == 0 && (norm[l] == 0 || norm[l] == '/')) {
            best = &g_maps[i];
            best_len = l;
        }
    }
    if (best) snprintf(out, n, "%s%s", best->host, norm + best_len);
    else snprintf(out, n, "%s/root%s", plat_data_dir(), norm);
    return out;
}

// ---- files another part of the app answers for ------------------------------------------------------
KnownFiles g_known_files;
void bionic_file_changed(const char *host) {
    if (g_known_files.changed) g_known_files.changed(host);
    sf_changed(host);
}
// Only a folder that is really gone has changed. In every language but English the game wants to remove the folders of 13 English packages at every start, with
// their files still in them: that fails and changes nothing. (Up to 0.5.1 all that is kept for the next start was thrown away for it, every time.)
bool bionic_remove_folder(const char *host) {
    if (rmdir(host) != 0) return false;
    bionic_file_changed(host);
    return true;
}

// ---- registration --------------------------------------------------------------------------------
static const SymEntry g_errno_syms[] = { SYM_AS("__errno", bionic_errno_ptr), SYM_END };

extern void bionic_string_init(void);
extern uintptr_t g_bionic_stack_guard;

void bionic_init(void) {
    bionic_string_init();
    plat_random(&g_bionic_stack_guard, sizeof g_bionic_stack_guard);
    // Android folders the game may use -> ours (see bionic_path)
    char host[256];
    const char *d = plat_data_dir();
    snprintf(host, sizeof host, "%s/app", d);
    bionic_add_path_map("/data/data/" BIONIC_PACKAGE, host);
    bionic_add_path_map("/data/user/0/" BIONIC_PACKAGE, host);
    snprintf(host, sizeof host, "%s/sdcard", d);
    bionic_add_path_map("/sdcard", host);
    bionic_add_path_map("/storage/emulated/0", host);
    snprintf(host, sizeof host, "%s/game.apk", d);
    bionic_add_path_map(BIONIC_APK_PATH, host);
    bionic_set_cwd("/");
}

void bionic_register_all(void) {
    sym_register_table(g_errno_syms);
    sym_register_table(g_bionic_string_syms);
    sym_register_table(g_bionic_heap_syms);
    sym_register_table(g_bionic_stdio_syms);
    sym_register_table(g_bionic_fs_syms);
    sym_register_table(g_bionic_pthread_syms);
    sym_register_table(g_bionic_time_syms);
    sym_register_table(g_bionic_math_syms);
    sym_register_table(g_bionic_sys_syms);
    sym_register_table(g_bionic_net_syms);
    sym_register_table(g_bionic_dl_syms);
    sym_register_table(g_bionic_regex_syms);
    sym_register_table(g_android_misc_syms);
    sym_register_table(g_zlib_syms);
}
