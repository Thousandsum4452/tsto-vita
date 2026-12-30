#pragma once
// Stand-ins for Android's C library (bionic) as the game's 32-bit ARM libraries see it.
// Our own code is built for the Vita's newlib (or glibc on the bench), so wherever Android lays a
// structure out differently, or numbers a flag differently, the stand-in converts.
//
// Calling convention: the game was built for Android's "softfp" ABI (float and double arguments
// in integer registers), our code for "hard float" (in VFP registers). Every stand-in that takes or
// returns a float/double is declared SFP so the compiler uses the game's convention for it.
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include "../loader/symbols.h"

#if defined(__arm__)
#define SFP __attribute__((pcs("aapcs")))
#else
#define SFP
#endif

// ---- tables each file registers (src/android/*.c) -------------------------------------------------
size_t bionic_block_size(void *p);              // of a block that the game asked for (heap.c)
// For big blocks of our own: from the heap, or lent by the graphics when it is full. NULL: neither has any
void *heap_take(size_t n);
void *heap_take_spare(size_t n);                 // NULL unless the heap has plenty: for what is only good to have
void *heap_take_to_keep(size_t n);               // the same for what stays: it leaves the rooms for the saves alone
void heap_give(void *p);
size_t heap_left(void);                          // so much is free in the heap itself, as of two seconds ago at most
bool heap_is_full(void);                         // it was, once: big blocks are lent since then
typedef struct { unsigned pages_kb, empty_kb, in_use_kb; } HeapPages;
HeapPages heap_pages(void);                      // the pages of the small blocks: all, those with nothing in them, and what is in use in the others
extern void (*bionic_game_log)(const char *line);                            // sees what the game writes to Android's log (any thread)
int heap_rooms_in_use(void);                     // more than 0: a save is being made or written
void heap_keep_room(size_t n);                    // for blocks of up to n bytes, as one save of a big town needs them (heap.c)

extern const SymEntry g_bionic_string_syms[], g_bionic_heap_syms[], g_bionic_stdio_syms[], g_bionic_fs_syms[],
    g_bionic_pthread_syms[], g_bionic_time_syms[], g_bionic_math_syms[], g_bionic_sys_syms[],
    g_bionic_net_syms[], g_bionic_dl_syms[], g_bionic_regex_syms[], g_android_misc_syms[], g_zlib_syms[];
void bionic_register_all(void);
void bionic_init(void);                   // before the game's constructors (stack guard, stdio, ...)

// ---- Android paths -> our folders ---------------------------------------------------------------
// The game's writable folder (what we tell it through Java) and Android paths it may build itself
// all end up under our data folder. Returns out.
const char *bionic_path(const char *android_path, char *out, size_t n);
void bionic_add_path_map(const char *android_prefix, const char *host_dir);
void bionic_normalize(const char *in, char *out, size_t n);   // absolute, no "." / ".."
const char *bionic_cwd(void);
void bionic_set_cwd(const char *android_path);

// Files that another part of the app answers for, so the memory card is not asked: the content packages
// (src/content/packages.c). Host paths. The file calls ask here first.
typedef enum { FILE_NOT_KNOWN, FILE_IS_FOLDER, FILE_IS_FILE } KnownFile;
typedef struct {
    KnownFile (*stat)(const char *host, uint64_t *size);
    // The next entry of a folder (all of them folders themselves). *at is 0 at first; false: no more, or not known
    bool (*next)(const char *folder, int *at, char *name, size_t n);
    FILE *(*open)(const char *host);             // to read it; NULL: open the file on the card
    void (*open_failed)(const char *host);       // the card did not have it
    void (*changed)(const char *host);           // the game is about to write, delete or rename it
    // For what open() gave by its number (rf_open_content): is this piece kept ready? And: it came from the card
    bool (*ready)(int id, uint32_t at, void *dst, size_t n);
    void (*was_read)(int id, uint32_t at, const void *data, size_t n);
    // In play, pieces of 16 KB that the thread that draws had to wait for: once more from where they lie together (content/album.c), and to be put there
    bool (*piece)(int id, uint32_t number, void *to, size_t n);
    void (*piece_was_read)(int id, uint32_t number, const void *data, size_t n);
    bool (*in_one_go)(void);                     // a whole town is read just now: no pieces, they are for reading here and there
    size_t (*ahead)(int id, uint32_t at, void *to, size_t n);                // was it read ahead? How much there was; 0: it comes from its package
    void (*came)(int id, uint32_t at, const void *data, size_t n, size_t asked);         // it came from its package
} KnownFiles;
extern KnownFiles g_known_files;                 // all set, or all NULL (bionic_common.c)
void bionic_file_changed(const char *host);
bool bionic_remove_folder(const char *host);     // false: it is still there (errno says why)
// How many files the game has opened with fopen() so far, and the last one (for the log: what is it busy with?)
unsigned bionic_file_opens(char *last, size_t n);

// ---- Android's errno numbers (Linux) where newlib differs ---------------------------------------
enum {
    B_EPERM = 1, B_ENOENT = 2, B_ESRCH = 3, B_EINTR = 4, B_EIO = 5, B_EBADF = 9, B_EAGAIN = 11, B_ENOMEM = 12, B_EACCES = 13, B_EBUSY = 16,
    B_EEXIST = 17, B_ENOTDIR = 20, B_EISDIR = 21, B_EINVAL = 22, B_ENOSPC = 28, B_ESPIPE = 29, B_EPIPE = 32, B_ERANGE = 34, B_EDEADLK = 35,
    B_ENOSYS = 38, B_ENOTEMPTY = 39, B_ENOTSOCK = 88, B_EOPNOTSUPP = 95, B_EAFNOSUPPORT = 97, B_EADDRINUSE = 98,
    B_ECONNRESET = 104, B_EISCONN = 106, B_ENOTCONN = 107, B_ETIMEDOUT = 110, B_ECONNREFUSED = 111,
    B_EALREADY = 114, B_EINPROGRESS = 115,
};
void bionic_set_errno(int android_errno);
int *bionic_errno_ptr(void);              // what __errno() returns to the game
int bionic_errno_from_host(int host_errno);
void bionic_errno_from_host_now(void);    // translate the current host errno in place

// ---- the game's clock (the timer settings move it; see libc_time.c) ------------------------------
int64_t bionic_clock_offset_ms(void);
void bionic_set_clock_offset_ms(int64_t ms);
int64_t bionic_now_us(void);              // the game's wall clock (real clock + offset)
int64_t bionic_days(int64_t year, unsigned month, unsigned day);             // since 1970-01-01
int bionic_notice_sleep(void);            // before each frame: how many seconds the console was in standby since the last call

// ---- sockets (libc_net.c): answered in-process by the built-in server ----------------------------
#define BIONIC_SOCK_FD_BASE 900            // socket fds are 900..1023 (fd_set holds 1024)
bool net_is_socket_fd(int fd);
int net_read(int fd, void *buf, size_t n);
int net_write(int fd, const void *buf, size_t n);
int net_close(int fd);

uint32_t bionic_thread_self(void);         // what pthread_self() gives the game: its own number for the running thread

// ---- shared helpers ------------------------------------------------------------------------------
int bionic_host_open_flags(int android_flags);

// ---- bitmaps (libjnigraphics): the Java side answers for its Bitmap objects ----------------------
typedef bool (*BionicBitmapHook)(void *jbitmap, uint32_t *w, uint32_t *h, uint32_t *stride, void **pixels);
extern BionicBitmapHook g_bionic_bitmap_hook;

// ---- the Android package we pretend to be (paths the game is told through Java) ------------------
#define BIONIC_PACKAGE "com.ea.game.simpsons4_row"
#define BIONIC_APK_PATH "/data/app/" BIONIC_PACKAGE "-1/base.apk"
#define BIONIC_FILES_DIR "/data/data/" BIONIC_PACKAGE "/files"
#define BIONIC_CACHE_DIR "/data/data/" BIONIC_PACKAGE "/cache"
#define BIONIC_EXTERNAL_DIR "/storage/emulated/0/Android/data/" BIONIC_PACKAGE "/files"
