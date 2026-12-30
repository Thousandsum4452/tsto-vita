// The test bench: 32-bit ARM Linux (built with arm-linux-gnueabihf-gcc, the same hard-float calling
// convention as the Vita) run under qemu-arm on a PC. Memory is plain mmap; no screen.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "../platform.h"
#include "../../core/log.h"
#include <dirent.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>
#include <sys/time.h>
#include <signal.h>
#include <pthread.h>
#include <ucontext.h>
#include "../../core/crash.h"

static bool map_fixed(uintptr_t addr, size_t size, int prot) {
    void *p = mmap((void *)addr, size, prot, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (p == MAP_FAILED) return false;
    if ((uintptr_t)p != addr) { munmap(p, size); return false; }
    return true;
}

// Code stays writable on the bench (it is the Vita's kubridge that needs special writes).
bool plat_map_code(uintptr_t addr, size_t size) { return map_fixed(addr, size, PROT_READ | PROT_WRITE | PROT_EXEC); }
bool plat_map_data(uintptr_t addr, size_t size) { return map_fixed(addr, size, PROT_READ | PROT_WRITE); }
void plat_code_write(void *dst, const void *src, size_t n) { memcpy(dst, src, n); }
void plat_flush_code(void *addr, size_t n) { __builtin___clear_cache((char *)addr, (char *)addr + n); }
uintptr_t plat_image_area(void) { return 0x60000000u; }

void plat_photo_export(const char *path) { (void)path; }
const char *plat_data_dir(void) {
    const char *d = getenv("TSTO_BENCH_DIR");
    return d && *d ? d : "bench-data";
}
uint64_t plat_ms(void) { return plat_us() / 1000; }
void plat_sleep_ms(unsigned ms) { usleep(ms * 1000u); }
static uint64_t real_us(void);
void plat_wait_for_screen(void) { usleep(16667 - (useconds_t)(real_us() % 16667)); }
bool plat_is_bench(void) { return true; }
// BENCH_FAST=8: from bench_go_fast() on the game's time goes so many times as fast (quicker dialogues, for "playall")
static int64_t g_fast_from, g_fast_by;
static uint64_t real_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000 + (uint64_t)t.tv_nsec / 1000; }
void bench_go_fast(int times) { if (!g_fast_by) { g_fast_from = (int64_t)real_us(); g_fast_by = times; } }
uint64_t plat_us(void) { const uint64_t t = real_us(); return g_fast_by > 1 ? t + (uint64_t)(((int64_t)t - g_fast_from) * (g_fast_by - 1)) : t; }
int64_t bench_later_us;                          // the real clock goes ahead by this: a standby, or a later day
int64_t plat_realtime_us(void) { struct timeval tv; gettimeofday(&tv, NULL); return (int64_t)tv.tv_sec * 1000000 + tv.tv_usec + bench_later_us; }
int32_t plat_utc_offset_s(void) {
    time_t now = time(NULL);
    struct tm lt;
    localtime_r(&now, &lt);
    return (int32_t)lt.tm_gmtoff;
}
void plat_thread_is(ThreadKind kind) { (void)kind; }
uint32_t plat_thread_id(void) { return (uint32_t)syscall(SYS_gettid); }
void plat_random(void *buf, size_t n) {
    FILE *f = fopen("/dev/urandom", "rb");
    if (!f || fread(buf, 1, n, f) != n) { for (size_t i = 0; i < n; i++) ((unsigned char *)buf)[i] = (unsigned char)rand(); }
    if (f) fclose(f);
}
bool plat_disk_space(const char *path, uint64_t *total, uint64_t *avail) {
    struct statvfs v;
    if (statvfs(path, &v) != 0 && statvfs(".", &v) != 0) return false;
    *total = (uint64_t)v.f_blocks * v.f_frsize;
    *avail = (uint64_t)v.f_bavail * v.f_frsize;
    return true;
}
int plat_home_page(const char *dir) { LOGI("bench", "the home screen's page would come from %s", dir); return 0; }
int plat_app_stamp(void) { return 1; }
int plat_open(const char *path, bool write) { return open(path, write ? O_WRONLY | O_CREAT | O_TRUNC : O_RDONLY, 0666); }
int plat_open_more(const char *path) { return open(path, O_RDWR | O_CREAT, 0666); }
int plat_read(int h, void *buf, size_t n) { return (int)read(h, buf, n); }
int plat_read_at(int h, void *buf, size_t n, int64_t offset) { return (int)pread(h, buf, n, (off_t)offset); }
int plat_write(int h, const void *buf, size_t n) { return (int)write(h, buf, n); }
bool plat_seek(int h, int64_t offset) { return lseek(h, (off_t)offset, SEEK_SET) == (off_t)offset; }
int64_t plat_size(int h) {
    int64_t size = lseek(h, 0, SEEK_END);
    lseek(h, 0, SEEK_SET);
    return size;
}
void plat_close(int h) { close(h); }
int plat_dirent_type(const void *dirent) {
    const struct dirent *e = dirent;
    return e->d_type == DT_DIR ? 1 : e->d_type == DT_REG ? 2 : 0;
}

void plat_exit(int code) { fflush(NULL); _exit(code); }

static void on_crash(int sig, siginfo_t *si, void *ctx) {
    ucontext_t *uc = ctx;
    const mcontext_t *m = &uc->uc_mcontext;
    CrashInfo c = { .fault_addr = (uint32_t)(uintptr_t)si->si_addr, .cpsr = (uint32_t)m->arm_cpsr };
    const unsigned long *regs = &m->arm_r0;      // r0..r10, fp, ip, sp, lr, pc follow each other
    for (int i = 0; i < 16; i++) c.r[i] = (uint32_t)regs[i];
    c.what = sig == SIGSEGV ? "memory fault" : sig == SIGILL ? "illegal instruction" : sig == SIGBUS ? "bus error" :
             sig == SIGFPE ? "arithmetic fault" : "abort";
    crash_report(&c);
    _exit(128 + sig);
}

bool plat_readable(uintptr_t a) {
    static int out = -1;
    if (out < 0) out = open("/dev/random", O_WRONLY);        // the kernel says when it can't read a buffer it is given
    return write(out, (const void *)a, 4) == 4;
}

uintptr_t plat_stack_end(uintptr_t sp) {
    pthread_attr_t a;
    void *lo;
    size_t n;
    if (pthread_getattr_np(pthread_self(), &a) != 0) return 0;
    pthread_attr_getstack(&a, &lo, &n);
    pthread_attr_destroy(&a);
    uintptr_t hi = (uintptr_t)lo + n;
    return sp >= (uintptr_t)lo && sp < hi ? hi : 0;
}

uintptr_t plat_stack_start(void) {
    pthread_attr_t a;
    void *lo = NULL;
    size_t n, guard = 0;
    if (pthread_getattr_np(pthread_self(), &a) != 0) return 0;
    pthread_attr_getstack(&a, &lo, &n);
    pthread_attr_getguardsize(&a, &guard);
    pthread_attr_destroy(&a);
    return (uintptr_t)lo + guard;
}

void plat_install_crash_handler(void) {
    static char alt[64 * 1024];
    stack_t ss = { .ss_sp = alt, .ss_size = sizeof alt };
    sigaltstack(&ss, NULL);
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_sigaction = on_crash;
    sa.sa_flags = SA_SIGINFO | SA_ONSTACK;
    int sigs[] = { SIGSEGV, SIGILL, SIGBUS, SIGFPE };
    for (int i = 0; i < 4; i++) sigaction(sigs[i], &sa, NULL);
}

void *plat_more_memory(size_t n) { (void)n; return NULL; }                   // (the bench is there to see that it is not needed)
size_t plat_memory_size(const void *p) { (void)p; return 0; }
bool plat_give_memory(void *p) { (void)p; return false; }
