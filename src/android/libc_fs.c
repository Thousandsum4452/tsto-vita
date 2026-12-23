// Files, folders and memory maps.
// Every path the game gives is an Android path; bionic_path() turns it into one under our data folder.
// File descriptors: files are the host's own fds; sockets and pipes are ours (BIONIC_SOCK_FD_BASE and
// up) and go to libc_net.c.
#include "bionic.h"
#include "savefiles.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <malloc.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <unistd.h>

#define HOSTPATH(var, p) char var[512]; bionic_path((p), var, sizeof var)

// Returns -1 with the game's errno set from the host's.
static int fail(void) { bionic_errno_from_host_now(); return -1; }

// ---- Android's struct stat (32-bit ARM: the kernel's stat64, 104 bytes) -----------------------------
typedef struct {
    uint64_t st_dev;
    uint8_t pad0[4];
    uint32_t st_ino32;
    uint32_t st_mode, st_nlink, st_uid, st_gid;
    uint64_t st_rdev;
    uint8_t pad3[4];
    int64_t st_size;
    uint32_t st_blksize;
    uint64_t st_blocks;
    int32_t st_atime_s, st_atime_ns, st_mtime_s, st_mtime_ns, st_ctime_s, st_ctime_ns;
    uint64_t st_ino;
} BStat;
_Static_assert(sizeof(BStat) == 104, "bionic struct stat is 104 bytes");
_Static_assert(offsetof(BStat, st_size) == 48 && offsetof(BStat, st_blocks) == 64, "bionic stat layout");

#define B_S_IFDIR 0040000u
#define B_S_IFREG 0100000u

static void stat_to_bionic(const struct stat *h, BStat *b, uint32_t ino) {
    memset(b, 0, sizeof *b);
    b->st_dev = 1;
    b->st_ino32 = ino;
    b->st_ino = ino;
    b->st_mode = (S_ISDIR(h->st_mode) ? B_S_IFDIR : B_S_IFREG) | 0770u;
    b->st_nlink = 1;
    b->st_uid = b->st_gid = 10123;
    b->st_size = (int64_t)h->st_size;
    b->st_blksize = 4096;
    b->st_blocks = ((uint64_t)h->st_size + 511) / 512;
    b->st_atime_s = (int32_t)h->st_atime;
    b->st_mtime_s = (int32_t)h->st_mtime;
    b->st_ctime_s = (int32_t)h->st_ctime;
}

// A stable fake inode number per path, so code that compares inodes still works.
static uint32_t path_inode(const char *s) {
    uint32_t h = 2166136261u;
    while (*s) h = (h ^ (uint8_t)*s++) * 16777619u;
    return h | 1u;
}

// The host's stat(), or what is known without asking the memory card
static int host_stat(const char *host, struct stat *st) {
    uint64_t size = 0;
    int64_t when = 0;
    KnownFile k = g_known_files.stat ? g_known_files.stat(host, &size) : FILE_NOT_KNOWN;
    if (k == FILE_NOT_KNOWN) {
        const SfState own = sf_ask(host, &size, &when);
        if (own == SF_MISSING) { errno = ENOENT; return -1; }
        if (own == SF_THERE && when) k = FILE_IS_FILE;                       // (one that was found on the card: that has its time)
        else return stat(host, st);
    }
    memset(st, 0, sizeof *st);
    st->st_atime = st->st_mtime = st->st_ctime = (time_t)when;
    st->st_mode = k == FILE_IS_FOLDER ? S_IFDIR : S_IFREG;
    st->st_size = (off_t)size;
    return 0;
}

static int bx_stat(const char *path, BStat *b) {
    HOSTPATH(host, path);
    struct stat st;
    if (host_stat(host, &st) != 0) return fail();
    stat_to_bionic(&st, b, path_inode(host));
    return 0;
}
static int bx_fstat(int fd, BStat *b) {
    if (net_is_socket_fd(fd)) {
        memset(b, 0, sizeof *b);
        b->st_mode = 0140000u | 0777u;           // S_IFSOCK
        return 0;
    }
    struct stat st;
    if (fstat(fd, &st) != 0) return fail();
    stat_to_bionic(&st, b, 0x10000u + (uint32_t)fd);
    return 0;
}

// ---- opening, reading, writing --------------------------------------------------------------------
// /dev/urandom and /dev/random: one fd of ours that reads unpredictable bytes (libc++'s random_device opens
// it, and the game aborts if it cannot). It sits just below the socket fds.
#define RANDOM_FD (BIONIC_SOCK_FD_BASE - 1)

static int bx_open(const char *path, int flags, int mode) {
    if (path && (!strcmp(path, "/dev/urandom") || !strcmp(path, "/dev/random"))) return RANDOM_FD;
    HOSTPATH(host, path);
    if (flags & 3) bionic_file_changed(host);    // O_WRONLY 1, O_RDWR 2
    if (sf_is(host)) sf_leave(host);
    int fd = open(host, bionic_host_open_flags(flags), mode ? mode : 0666);
    if (fd < 0) { LOGD("file", "open %s failed", path); return fail(); }
    LOGD("file", "open %s -> %d", path, fd);
    return fd;
}
static int bx_open_2(const char *path, int flags) { return bx_open(path, flags, 0); }

static int bx_read(int fd, void *buf, size_t n) {
    if (net_is_socket_fd(fd)) return net_read(fd, buf, n);
    if (fd == RANDOM_FD) { plat_random(buf, n); return (int)n; }
    ssize_t r = read(fd, buf, n);
    return r < 0 ? fail() : (int)r;
}
static int bx_write(int fd, const void *buf, size_t n) {
    if (net_is_socket_fd(fd)) return net_write(fd, buf, n);
    if (fd == 1 || fd == 2) {                    // the game writing to stdout/stderr by number
        LOGI(fd == 1 ? "stdout" : "stderr", "%.*s", (int)n, (const char *)buf);
        return (int)n;
    }
    ssize_t r = write(fd, buf, n);
    return r < 0 ? fail() : (int)r;
}
static int bx_close(int fd) {
    if (net_is_socket_fd(fd)) return net_close(fd);
    if (fd == RANDOM_FD) return 0;
    if (fd >= 0 && fd <= 2) return 0;
    return close(fd) == 0 ? 0 : fail();
}
static long bx_lseek(int fd, long off, int whence) {
    if (net_is_socket_fd(fd)) { bionic_set_errno(29 /* ESPIPE */); return -1; }
    off_t r = lseek(fd, off, whence);
    return r < 0 ? fail() : (long)r;
}
static int64_t bx_lseek64(int fd, int64_t off, int whence) {
    if (net_is_socket_fd(fd)) { bionic_set_errno(29); return -1; }
    off_t r = lseek(fd, (off_t)off, whence);
    return r < 0 ? fail() : (int64_t)r;
}
static int bx_fsync(int fd) { return net_is_socket_fd(fd) ? 0 : (fsync(fd) == 0 ? 0 : fail()); }
static int bx_ftruncate(int fd, long len) { return ftruncate(fd, len) == 0 ? 0 : fail(); }

static int bx_fcntl(int fd, int cmd, int arg) {
    if (net_is_socket_fd(fd)) {
        extern int net_fcntl(int fd, int cmd, int arg);
        return net_fcntl(fd, cmd, arg);
    }
    switch (cmd) {
    case 1: case 2: return 0;                    // F_GETFD / F_SETFD (close-on-exec)
    case 3: return 2;                            // F_GETFL: read+write
    case 4: return 0;                            // F_SETFL
    default:
        LOGW("file", "fcntl(%d, %d) not supported", fd, cmd);
        bionic_set_errno(B_EINVAL);
        return -1;
    }
}
static int bx_ioctl(int fd, int req, void *arg) {
    if (net_is_socket_fd(fd)) {
        extern int net_ioctl(int fd, int req, void *arg);
        return net_ioctl(fd, req, arg);
    }
    LOGW("file", "ioctl(%d, 0x%x) not supported", fd, req);
    bionic_set_errno(B_EINVAL);
    return -1;
}
static int bx_dup2(int oldfd, int newfd) {
    LOGW("file", "dup2(%d, %d) not supported", oldfd, newfd);
    bionic_set_errno(B_EINVAL);
    return -1;
}
static int bx_sendfile(int out, int in, long *offset, size_t count) {
    char buf[16384];
    size_t done = 0;
    if (offset && lseek(in, *offset, SEEK_SET) < 0) return fail();
    while (done < count) {
        size_t want = count - done < sizeof buf ? count - done : sizeof buf;
        int r = bx_read(in, buf, want);
        if (r <= 0) break;
        if (bx_write(out, buf, (size_t)r) != r) return -1;
        done += (size_t)r;
    }
    if (offset) *offset += (long)done;
    return (int)done;
}

// ---- paths --------------------------------------------------------------------------------------------
static int bx_access(const char *path, int mode) {
    HOSTPATH(host, path);
    struct stat st;
    (void)mode;
    return host_stat(host, &st) == 0 ? 0 : fail();
}
static int bx_mkdir(const char *path, int mode) {
    HOSTPATH(host, path);
    sf_changed(host);
    (void)mode;
    return mkdir(host, 0777) == 0 ? 0 : fail();
}
static int bx_rmdir(const char *path) { HOSTPATH(host, path); bionic_file_changed(host); return rmdir(host) == 0 ? 0 : fail(); }
static int remove_file(const char *host) {
    if (sf_is(host)) return sf_remove(host) == 0 ? 0 : fail();
    bionic_file_changed(host);
    return unlink(host) == 0 ? 0 : fail();
}
static int bx_unlink(const char *path) { HOSTPATH(host, path); return remove_file(host); }
static int bx_remove(const char *path) {
    HOSTPATH(host, path);
    struct stat st;
    uint64_t size;
    int64_t when;
    if (sf_ask(host, &size, &when) == SF_NOT_KNOWN && stat(host, &st) == 0 && S_ISDIR(st.st_mode)) {
        bionic_file_changed(host);
        return rmdir(host) == 0 ? 0 : fail();
    }
    return remove_file(host);
}
static int bx_rename(const char *from, const char *to) {
    HOSTPATH(a, from);
    HOSTPATH(b, to);
    bionic_file_changed(a);
    bionic_file_changed(b);
    // The Vita refuses to rename onto an existing file; Android replaces it.
    struct stat st;
    if (stat(b, &st) == 0 && !S_ISDIR(st.st_mode)) unlink(b);
    return rename(a, b) == 0 ? 0 : fail();
}
static int bx_truncate(const char *path, long len) { HOSTPATH(host, path); bionic_file_changed(host); return truncate(host, len) == 0 ? 0 : fail(); }

// Permissions, owners and times don't exist on the Vita's file system: succeed if the file exists.
static int exists_or_fail(const char *path) { return bx_access(path, 0); }
static int bx_chmod(const char *path, int mode) { (void)mode; return exists_or_fail(path); }
static int bx_fchmod(int fd, int mode) { (void)fd; (void)mode; return 0; }
static int bx_fchmodat(int dirfd, const char *path, int mode, int flags) { (void)dirfd; (void)mode; (void)flags; return exists_or_fail(path); }
static int bx_fchown(int fd, int uid, int gid) { (void)fd; (void)uid; (void)gid; return 0; }
static int bx_utimes(const char *path, const void *tv) { (void)tv; return exists_or_fail(path); }
static int bx_utimensat(int dirfd, const char *path, const void *ts, int flags) { (void)dirfd; (void)ts; (void)flags; return exists_or_fail(path); }

static int bx_readlink(const char *path, char *buf, size_t n) {
    (void)path; (void)buf; (void)n;
    bionic_set_errno(B_EINVAL);                 // nothing is a symbolic link here
    return -1;
}
static int bx_symlink(const char *target, const char *path) {
    LOGW("file", "symlink %s -> %s not supported", path, target);
    bionic_set_errno(B_EPERM);
    return -1;
}
static int bx_link(const char *from, const char *to) {
    LOGW("file", "link %s -> %s not supported", to, from);
    bionic_set_errno(B_EPERM);
    return -1;
}
static long bx_pathconf(const char *path, int name) {
    (void)path;
    return name == 3 ? 255 : name == 4 ? 1024 : -1;    // _PC_NAME_MAX, _PC_PATH_MAX
}

static char *bx_realpath(const char *path, char *resolved) {
    char norm[512];
    bionic_normalize(path, norm, sizeof norm);
    HOSTPATH(host, norm);
    struct stat st;
    sf_changed(host);
    if (stat(host, &st) != 0) { fail(); return NULL; }
    if (!resolved) return strdup(norm);
    snprintf(resolved, 4096, "%s", norm);       // PATH_MAX on Android is 4096
    return resolved;
}
static char *bx_getcwd(char *buf, size_t n) {
    const char *cwd = bionic_cwd();
    if (!buf) return strdup(cwd);
    if (strlen(cwd) + 1 > n) { bionic_set_errno(B_ERANGE); return NULL; }
    return strcpy(buf, cwd);
}
static int bx_chdir(const char *path) {
    char norm[512];
    bionic_normalize(path, norm, sizeof norm);
    HOSTPATH(host, norm);
    struct stat st;
    if (stat(host, &st) != 0) return fail();
    if (!S_ISDIR(st.st_mode)) { bionic_set_errno(B_ENOTDIR); return -1; }
    bionic_set_cwd(norm);
    return 0;
}

// Android's statfs (32-bit ARM: the kernel's statfs64, packed to 4 bytes, 84 bytes)
typedef struct __attribute__((packed, aligned(4))) {
    uint32_t f_type, f_bsize;
    uint64_t f_blocks, f_bfree, f_bavail, f_files, f_ffree;
    int32_t f_fsid[2];
    uint32_t f_namelen, f_frsize, f_flags, f_spare[4];
} BStatfs;
_Static_assert(sizeof(BStatfs) == 84, "bionic statfs is 84 bytes");

static int bx_statfs(const char *path, BStatfs *b) {
    HOSTPATH(host, path);
    uint64_t total = 0, avail = 0;
    if (!plat_disk_space(host, &total, &avail)) { total = 16ull << 30; avail = 8ull << 30; }
    memset(b, 0, sizeof *b);
    b->f_type = 0xEF53;                          // ext4
    b->f_bsize = b->f_frsize = 4096;
    b->f_blocks = total / 4096;
    b->f_bfree = b->f_bavail = avail / 4096;
    b->f_files = 1u << 20;
    b->f_ffree = 1u << 19;
    b->f_namelen = 255;
    return 0;
}

// ---- folders ------------------------------------------------------------------------------------------
// Android's struct dirent (280 bytes); DIR is ours.
typedef struct {
    uint64_t d_ino;
    int64_t d_off;
    uint16_t d_reclen;
    uint8_t d_type;
    char d_name[256];
} BDirent;
_Static_assert(offsetof(BDirent, d_name) == 19, "bionic dirent layout");

typedef struct {
    DIR *host;                                   // NULL: a folder of g_known_files, not read from the card
    int known_at;
    char path[512];                              // host path of the folder
    BDirent ent;
    long pos;
} BDir;
enum { B_DT_DIR = 4, B_DT_REG = 8 };

static BDir *bx_opendir(const char *path) {
    HOSTPATH(host, path);
    char first[256];
    int at = 0;
    bool known = g_known_files.next && g_known_files.next(host, &at, first, sizeof first);
    sf_changed(host);
    DIR *d = known ? NULL : opendir(host);
    if (!known && !d) { fail(); return NULL; }
    BDir *bd = calloc(1, sizeof *bd);
    bd->host = d;
    snprintf(bd->path, sizeof bd->path, "%s", host);
    return bd;
}
static BDirent *bx_readdir(BDir *bd) {
    if (!bd) return NULL;
    BDirent *b = &bd->ent;
    memset(b, 0, sizeof *b);
    char full[800];
    if (!bd->host) {
        if (!g_known_files.next(bd->path, &bd->known_at, b->d_name, sizeof b->d_name)) return NULL;
        b->d_type = B_DT_DIR;
        snprintf(full, sizeof full, "%s/%s", bd->path, b->d_name);
    } else {
        struct dirent *e = readdir(bd->host);
        if (!e) return NULL;
        snprintf(b->d_name, sizeof b->d_name, "%s", e->d_name);
        snprintf(full, sizeof full, "%s/%s", bd->path, e->d_name);
        int type = plat_dirent_type(e);          // the entry says it: another look-up takes 5 to 10 ms on the Vita
        struct stat st;
        if (!type) type = stat(full, &st) != 0 ? 0 : S_ISDIR(st.st_mode) ? 1 : 2;
        b->d_type = type == 1 ? B_DT_DIR : type == 2 ? B_DT_REG : 0;
    }
    bd->ent.d_ino = path_inode(full);
    bd->ent.d_off = ++bd->pos;
    bd->ent.d_reclen = sizeof bd->ent;
    return &bd->ent;
}
static int bx_closedir(BDir *bd) {
    if (!bd) return -1;
    if (bd->host) closedir(bd->host);
    free(bd);
    return 0;
}

// ---- fts (walking a folder tree) ---------------------------------------------------------------------
// Android's FTSENT (32-bit). We fill the fields a caller reads: path, name, level, info, statp.
typedef struct BFtsEnt {
    struct BFtsEnt *fts_cycle, *fts_parent, *fts_link;
    long fts_number;
    void *fts_pointer;
    char *fts_accpath, *fts_path;
    int fts_errno, fts_symfd;
    size_t fts_pathlen, fts_namelen;
    uint32_t fts_ino, fts_dev, fts_nlink;
    short fts_level;
    unsigned short fts_info, fts_flags, fts_instr;
    BStat *fts_statp;
    char fts_name[256];
} BFtsEnt;
_Static_assert(offsetof(BFtsEnt, fts_level) == 56 && offsetof(BFtsEnt, fts_name) == 68, "bionic FTSENT layout");

enum { FTS_D = 1, FTS_DP = 6, FTS_F = 8, FTS_NS = 10 };

typedef struct FtsFrame { BDir *dir; char path[512]; short level; struct FtsFrame *up; } FtsFrame;
typedef struct {
    char **roots; int nroots, next_root;
    FtsFrame *top;
    BFtsEnt ent;
    BStat st;
    char path[512];
} BFts;

static BFts *bx_fts_open(char *const *paths, int options, void *compar) {
    (void)options; (void)compar;
    BFts *f = calloc(1, sizeof *f);
    while (paths && paths[f->nroots]) f->nroots++;
    f->roots = calloc((size_t)f->nroots + 1, sizeof(char *));
    for (int i = 0; i < f->nroots; i++) f->roots[i] = strdup(paths[i]);
    return f;
}

static BFtsEnt *fts_fill(BFts *f, const char *path, short level, int info_if_ok) {
    BFtsEnt *e = &f->ent;
    memset(e, 0, sizeof *e);
    snprintf(f->path, sizeof f->path, "%s", path);
    e->fts_path = e->fts_accpath = f->path;
    e->fts_pathlen = strlen(f->path);
    const char *slash = strrchr(path, '/');
    snprintf(e->fts_name, sizeof e->fts_name, "%s", slash && slash[1] ? slash + 1 : path);
    e->fts_namelen = strlen(e->fts_name);
    e->fts_level = level;
    e->fts_statp = &f->st;
    if (bx_stat(path, &f->st) != 0) e->fts_info = FTS_NS;
    else e->fts_info = (unsigned short)((f->st.st_mode & B_S_IFDIR) ? info_if_ok : FTS_F);
    return e;
}

static BFtsEnt *bx_fts_read(BFts *f) {
    for (;;) {
        if (!f->top) {
            if (f->next_root >= f->nroots) return NULL;
            const char *root = f->roots[f->next_root++];
            BFtsEnt *e = fts_fill(f, root, 0, FTS_D);
            if (e->fts_info == FTS_D) {
                FtsFrame *fr = calloc(1, sizeof *fr);
                snprintf(fr->path, sizeof fr->path, "%s", root);
                fr->dir = bx_opendir(root);
                fr->level = 0;
                f->top = fr;
                fts_fill(f, root, 0, FTS_D);   // opendir may have changed f->path's neighbours
            }
            return &f->ent;
        }
        FtsFrame *fr = f->top;
        BDirent *d = fr->dir ? bx_readdir(fr->dir) : NULL;
        if (!d) {                                // folder finished: post-order entry
            f->top = fr->up;
            if (fr->dir) bx_closedir(fr->dir);
            BFtsEnt *e = fts_fill(f, fr->path, fr->level, FTS_DP);
            free(fr);
            return e;
        }
        if (!strcmp(d->d_name, ".") || !strcmp(d->d_name, "..")) continue;
        char child[512];
        snprintf(child, sizeof child, "%s/%s", fr->path, d->d_name);
        BFtsEnt *e = fts_fill(f, child, (short)(fr->level + 1), FTS_D);
        if (e->fts_info == FTS_D) {
            FtsFrame *sub = calloc(1, sizeof *sub);
            snprintf(sub->path, sizeof sub->path, "%s", child);
            sub->dir = bx_opendir(child);
            sub->level = (short)(fr->level + 1);
            sub->up = fr;
            f->top = sub;
            fts_fill(f, child, sub->level, FTS_D);
        }
        return &f->ent;
    }
}

static int bx_fts_close(BFts *f) {
    if (!f) return 0;
    while (f->top) {
        FtsFrame *fr = f->top;
        f->top = fr->up;
        if (fr->dir) bx_closedir(fr->dir);
        free(fr);
    }
    for (int i = 0; i < f->nroots; i++) free(f->roots[i]);
    free(f->roots);
    free(f);
    return 0;
}

// ---- memory maps --------------------------------------------------------------------------------------
// There is no virtual memory to map files into: a map is plain memory, filled from the file once.
// Changes to a "shared" file map are not written back (the game only reads its maps, as far as seen).
typedef struct { void *addr; size_t len; } MapEntry;
static MapEntry g_maps_tbl[256];
static pthread_mutex_t g_map_mtx = PTHREAD_MUTEX_INITIALIZER;
#define B_MAP_FAILED ((void *)-1)

static void *bx_mmap(void *addr, size_t len, int prot, int flags, int fd, long off) {
    (void)addr; (void)prot;
    if (!len) { bionic_set_errno(B_EINVAL); return B_MAP_FAILED; }
    size_t alen = (len + 4095) & ~(size_t)4095;
    void *p = memalign(4096, alen);
    if (!p) { bionic_set_errno(B_ENOMEM); return B_MAP_FAILED; }
    memset(p, 0, alen);
    if (!(flags & 0x20)) {                       // not MAP_ANONYMOUS: copy the file's bytes in
        if (net_is_socket_fd(fd) || lseek(fd, off, SEEK_SET) < 0) { free(p); bionic_set_errno(B_EBADF); return B_MAP_FAILED; }
        size_t got = 0;
        while (got < len) {
            ssize_t r = read(fd, (char *)p + got, len - got);
            if (r <= 0) break;
            got += (size_t)r;
        }
        LOGD("file", "mmap fd %d: %zu bytes", fd, got);
    }
    pthread_mutex_lock(&g_map_mtx);
    int slot = -1;
    for (int i = 0; i < 256; i++) if (!g_maps_tbl[i].addr) { slot = i; break; }
    if (slot >= 0) g_maps_tbl[slot] = (MapEntry){p, alen};
    pthread_mutex_unlock(&g_map_mtx);
    if (slot < 0) LOGW("file", "too many memory maps; this one will never be freed");
    return p;
}
static int bx_munmap(void *addr, size_t len) {
    pthread_mutex_lock(&g_map_mtx);
    for (int i = 0; i < 256; i++) {
        if (g_maps_tbl[i].addr == addr) {
            if (((len + 4095) & ~(size_t)4095) < g_maps_tbl[i].len) LOGW("file", "partial munmap (%zu of %zu bytes) frees the whole map", len, g_maps_tbl[i].len);
            free(addr);
            g_maps_tbl[i].addr = NULL;
            pthread_mutex_unlock(&g_map_mtx);
            return 0;
        }
    }
    pthread_mutex_unlock(&g_map_mtx);
    LOGW("file", "munmap of unknown address %p", addr);
    return 0;
}
static void *bx_mremap(void *old, size_t old_len, size_t new_len, int flags) {
    (void)flags;
    void *p = bx_mmap(NULL, new_len, 3, 0x22, -1, 0);
    if (p == B_MAP_FAILED) return p;
    memcpy(p, old, old_len < new_len ? old_len : new_len);
    bx_munmap(old, old_len);
    return p;
}
static int bx_mprotect(void *addr, size_t len, int prot) { (void)addr; (void)len; (void)prot; return 0; }
static int bx_madvise(void *addr, size_t len, int advice) { (void)addr; (void)len; (void)advice; return 0; }
static int bx_mlock(const void *addr, size_t len) { (void)addr; (void)len; return 0; }

const SymEntry g_bionic_fs_syms[] = {
    SYM_AS("stat", bx_stat), SYM_AS("lstat", bx_stat), SYM_AS("fstat", bx_fstat),
    SYM_AS("open", bx_open), SYM_AS("__open_2", bx_open_2), SYM_AS("read", bx_read), SYM_AS("write", bx_write),
    SYM_AS("close", bx_close), SYM_AS("lseek", bx_lseek), SYM_AS("lseek64", bx_lseek64), SYM_AS("fsync", bx_fsync),
    SYM_AS("ftruncate", bx_ftruncate), SYM_AS("fcntl", bx_fcntl), SYM_AS("ioctl", bx_ioctl), SYM_AS("dup2", bx_dup2),
    SYM_AS("sendfile", bx_sendfile),
    SYM_AS("access", bx_access), SYM_AS("mkdir", bx_mkdir), SYM_AS("rmdir", bx_rmdir), SYM_AS("unlink", bx_unlink),
    SYM_AS("remove", bx_remove), SYM_AS("rename", bx_rename), SYM_AS("truncate", bx_truncate),
    SYM_AS("chmod", bx_chmod), SYM_AS("fchmod", bx_fchmod), SYM_AS("fchmodat", bx_fchmodat), SYM_AS("fchown", bx_fchown),
    SYM_AS("utimes", bx_utimes), SYM_AS("utimensat", bx_utimensat), SYM_AS("readlink", bx_readlink),
    SYM_AS("symlink", bx_symlink), SYM_AS("link", bx_link), SYM_AS("pathconf", bx_pathconf),
    SYM_AS("realpath", bx_realpath), SYM_AS("getcwd", bx_getcwd), SYM_AS("chdir", bx_chdir), SYM_AS("statfs", bx_statfs),
    SYM_AS("opendir", bx_opendir), SYM_AS("readdir", bx_readdir), SYM_AS("closedir", bx_closedir),
    SYM_AS("fts_open", bx_fts_open), SYM_AS("fts_read", bx_fts_read), SYM_AS("fts_close", bx_fts_close),
    SYM_AS("mmap", bx_mmap), SYM_AS("munmap", bx_munmap), SYM_AS("mremap", bx_mremap), SYM_AS("mprotect", bx_mprotect),
    SYM_AS("madvise", bx_madvise), SYM_AS("mlock", bx_mlock),
    SYM_END
};
