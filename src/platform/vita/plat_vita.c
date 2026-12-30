// The PS Vita under the loader.
// Code memory comes from the kubridge kernel plugin (the user installs kubridge.skprx): it can place a
// memory block at a fixed address, write into executable memory and flush the caches, which the
// Vita's user mode alone cannot. The game's libraries are mapped from 0x98000000 on.
#include "../platform.h"
#include "../../core/crash.h"
#include "../../core/log.h"
#include <kubridge.h>
#include <psp2/photoexport.h>
#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <dirent.h>
#include <psp2/io/devctl.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/rng.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/livearea.h>
#include <psp2/rtc.h>
#include <psp2/sysmodule.h>
#include <psp2/system_param.h>
#include <pthread.h>
#include <string.h>

#define IMAGE_AREA 0x98000000u
#ifndef SCE_KERNEL_MEMBLOCK_TYPE_USER_RX
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RX 0x0C20D050   // executable main memory (kernel headers name it)
#endif

static bool alloc_fixed(const char *name, SceKernelMemBlockType type, uintptr_t addr, size_t size) {
    SceKernelAllocMemBlockKernelOpt opt;
    memset(&opt, 0, sizeof opt);
    opt.size = sizeof opt;
    opt.attr = 0x1;                               // the block gets the virtual address in field_C
    opt.field_C = (SceUInt32)addr;
    SceUID id = kuKernelAllocMemBlock(name, type, (SceSize)size, &opt);
    if (id < 0) { LOGE("vita", "kubridge could not give %u KB at %#x (%#x)", (unsigned)(size / 1024), (unsigned)addr, (unsigned)id); return false; }
    void *base = NULL;
    sceKernelGetMemBlockBase(id, &base);
    if ((uintptr_t)base != addr) { LOGE("vita", "memory block at %p, wanted %#x", base, (unsigned)addr); return false; }
    return true;
}

bool plat_map_code(uintptr_t addr, size_t size) { return alloc_fixed("tsto_rx", SCE_KERNEL_MEMBLOCK_TYPE_USER_RX, addr, size); }
bool plat_map_data(uintptr_t addr, size_t size) { return alloc_fixed("tsto_rw", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, addr, size); }
void plat_code_write(void *dst, const void *src, size_t n) { kuKernelCpuUnrestrictedMemcpy(dst, src, (SceSize)n); }
void plat_flush_code(void *addr, size_t n) { kuKernelFlushCaches(addr, (SceSize)n); }
uintptr_t plat_image_area(void) { return IMAGE_AREA; }

// Is kubridge there? (an unresolved kubridge import fails instead of answering)
bool plat_vita_kubridge_ok(void) {
    SceKernelAllocMemBlockKernelOpt opt;
    memset(&opt, 0, sizeof opt);
    opt.size = sizeof opt;
    SceUID id = kuKernelAllocMemBlock("tsto_probe", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, 0x1000, &opt);
    if (id < 0) return false;
    sceKernelFreeMemBlock(id);
    return true;
}

void plat_photo_export(const char *path) {
    static char work[64 * 1024] __attribute__((aligned(64)));
    char made[1024];
    PhotoExportParam param;
    memset(&param, 0, sizeof param);
    param.version = 0x03150021;
    int r = sceSysmoduleLoadModule(SCE_SYSMODULE_PHOTO_EXPORT);
    if (r >= 0) r = scePhotoExportFromFile(path, &param, work, NULL, NULL, made, sizeof made);
    if (r >= 0) LOGI("photo", "it is in the Photos app too");
    else LOGW("photo", "the Photos app did not take the picture (%#x); it stays in photos/", (unsigned)r);
}

const char *plat_data_dir(void) { return "ux0:data/tsto-vita"; }
uint64_t plat_ms(void) { return sceKernelGetProcessTimeWide() / 1000; }
uint64_t plat_us(void) { return sceKernelGetProcessTimeWide(); }
void plat_sleep_ms(unsigned ms) { sceKernelDelayThread(ms * 1000); }
bool plat_is_bench(void) { return false; }

int64_t plat_realtime_us(void) {
    SceRtcTick t;
    sceRtcGetCurrentTickUtc(&t);                  // microseconds since 0001-01-01
    return (int64_t)t.tick - 62135596800LL * 1000000LL;
}

int32_t plat_utc_offset_s(void) {
    static int cached = -100000;
    if (cached == -100000) {
        int tz = 0, dst = 0;
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_TIME_ZONE, &tz);           // minutes
        sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_DAYLIGHT_SAVINGS, &dst);
        cached = (tz + (dst ? 60 : 0)) * 60;
    }
    return cached;
}

void plat_wait_for_screen(void) { sceDisplayWaitVblankStart(); }
void plat_thread_is(ThreadKind kind) {
    // A smaller number is more urgent. What isn't here has the usual 160: the sound, which comes before the game's own threads
    static const int urgent[] = { [THREAD_DRAWS] = 140, [THREAD_HAND] = 150, [THREAD_OF_THE_GAME] = 165, [THREAD_HELPS] = 170 };
    const SceUID me = sceKernelGetThreadId();
    sceKernelChangeThreadPriority(me, urgent[kind]);
    // Each may run on any of the three cores. (0.3.9 to 0.4.5: only the one that draws had the first. A save of the town and the sounds kept the other two busy for a second or two, and
    // whoever is less urgent stood still; when one of those had just taken a lock, the drawing waited for it as long, beside a core that had nothing to do.)
    sceKernelChangeThreadCpuAffinityMask(me, SCE_KERNEL_CPU_MASK_USER_ALL);
}
uint32_t plat_thread_id(void) { return (uint32_t)sceKernelGetThreadId(); }

void plat_random(void *buf, size_t n) {
    unsigned char *p = buf;
    while (n) {
        size_t k = n < 64 ? n : 64;
        sceKernelGetRandomNumber(p, (SceSize)k);
        p += k;
        n -= k;
    }
}

bool plat_disk_space(const char *host_path, uint64_t *total, uint64_t *avail) {
    char dev[8] = "ux0:";
    const char *colon = strchr(host_path, ':');
    if (colon && colon - host_path < 6) { memcpy(dev, host_path, (size_t)(colon - host_path + 1)); dev[colon - host_path + 1] = 0; }
    struct { SceOff max_size, free_size; SceSize cluster_size; void *unk; } info;
    memset(&info, 0, sizeof info);
    if (sceIoDevctl(dev, 0x3001, NULL, 0, &info, sizeof info) < 0) return false;
    *total = (uint64_t)info.max_size;
    *avail = (uint64_t)info.free_size;
    return true;
}

// The home screen does the work itself; it is only waited for, and not longer than ten seconds
int plat_home_page(const char *dir) {
    char title[16] = "";
    int r = sceAppMgrAppParamGetString(0, 12, title, sizeof title);          // 12: the title's number
    if (r >= 0) r = sceSysmoduleLoadModule(SCE_SYSMODULE_LIVEAREA);
    if (r < 0) return r;
    r = sceLiveAreaReplaceAllForTitleAsync(dir, title, NULL);
    if (r >= 0) {
        const uint64_t t0 = plat_ms();
        while ((r = sceLiveAreaGetStatus()) == 1 && plat_ms() - t0 < 10000) sceKernelDelayThread(20000);
        if (r == 1) return -1;                                               // still at it: the module has to stay
    }
    sceSysmoduleUnloadModule(SCE_SYSMODULE_LIVEAREA);
    return r;
}
int plat_app_stamp(void) {
    SceIoStat st;
    if (sceIoGetstat("app0:eboot.bin", &st) < 0) return 1;
    const SceDateTime *t = &st.st_mtime;
    return (int)((((t->month * 31u + t->day) * 24 + t->hour) * 60 + t->minute) * 60 + t->second) + t->year % 32 * 34000000 + 1;
}

int plat_open(const char *path, bool write) {
    SceUID h = sceIoOpen(path, write ? SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC : SCE_O_RDONLY, 0666);
    return h < 0 ? -1 : h;
}
int plat_open_more(const char *path) {
    SceUID h = sceIoOpen(path, SCE_O_RDWR | SCE_O_CREAT, 0666);
    return h < 0 ? -1 : h;
}
int plat_read(int h, void *buf, size_t n) { int k = sceIoRead(h, buf, (SceSize)n); return k < 0 ? -1 : k; }
int plat_read_at(int h, void *buf, size_t n, int64_t offset) { int k = sceIoPread(h, buf, (SceSize)n, offset); return k < 0 ? -1 : k; }
int plat_write(int h, const void *buf, size_t n) { int k = sceIoWrite(h, buf, (SceSize)n); return k < 0 ? -1 : k; }
bool plat_seek(int h, int64_t offset) { return sceIoLseek(h, offset, SCE_SEEK_SET) == offset; }
int64_t plat_size(int h) {
    int64_t size = sceIoLseek(h, 0, SCE_SEEK_END);
    sceIoLseek(h, 0, SCE_SEEK_SET);
    return size;
}
void plat_close(int h) { sceIoClose(h); }
int plat_dirent_type(const void *dirent) {
    const struct dirent *e = dirent;
    return SCE_S_ISDIR(e->d_stat.st_mode) ? 1 : SCE_S_ISREG(e->d_stat.st_mode) ? 2 : 0;
}

void plat_exit(int code) {
    log_flush();
    sceKernelExitProcess(code);
    for (;;) sceKernelDelayThread(1000000);
}

// ---- crashes: kubridge's exception handlers ---------------------------------------------------------
static void on_exception(KuKernelExceptionContext *e) {
    CrashInfo c;
    memset(&c, 0, sizeof c);
    const SceUInt32 *r = &e->r0;                  // r0..r12, sp, lr, pc follow each other
    for (int i = 0; i < 16; i++) c.r[i] = r[i];
    c.cpsr = e->SPSR;
    c.fault_addr = e->FAR;
    c.what = e->exceptionType == KU_KERNEL_EXCEPTION_TYPE_DATA_ABORT ? "memory fault (data abort)" :
             e->exceptionType == KU_KERNEL_EXCEPTION_TYPE_PREFETCH_ABORT ? "memory fault (prefetch abort)" : "illegal instruction";
    crash_report(&c);
    plat_exit(1);
}

bool plat_readable(uintptr_t a) { return a >= 0x10000 && sceKernelFindMemBlockByAddr((const void *)a, 4) >= 0; }

uintptr_t plat_stack_end(uintptr_t sp) {
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return 0;
    uintptr_t lo = (uintptr_t)info.stack, hi = lo + info.stackSize;
    return sp >= lo && sp < hi ? hi : 0;
}

uintptr_t plat_stack_start(void) {
    SceKernelThreadInfo info;
    memset(&info, 0, sizeof info);
    info.size = sizeof info;
    return sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0 ? 0 : (uintptr_t)info.stack;
}

void plat_install_crash_handler(void) {
    KuKernelExceptionHandlerOpt opt = { .size = sizeof opt };
    kuKernelRegisterExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_DATA_ABORT, on_exception, NULL, &opt);
    kuKernelRegisterExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_PREFETCH_ABORT, on_exception, NULL, &opt);
    kuKernelRegisterExceptionHandler(KU_KERNEL_EXCEPTION_TYPE_UNDEFINED_INSTRUCTION, on_exception, NULL, &opt);
}

// ---- memory when all else is used up ----------------------------------------------------------------------------------------
// What KEEP_FREE_MB (memory.h) left for the stacks and the system, and they didn't take. LEAVE of it is for threads that come later.
static struct { void *base; size_t size; SceUID id; } g_more[16];
static unsigned g_nmore;                         // in use: nobody has to look while there are none
static pthread_mutex_t g_more_lock = PTHREAD_MUTEX_INITIALIZER;
void *plat_more_memory(size_t n) {
    enum { LEAVE = 6 << 20, LEAST = 64 << 10 };
    SceKernelFreeMemorySizeInfo info = { .size = sizeof info };
    const size_t size = (n + 0xfffu) & ~(size_t)0xfffu;
    void *base = NULL;
    if (n < LEAST || n > 64u << 20) return NULL;
    pthread_mutex_lock(&g_more_lock);
    for (int i = 0; i < 16 && !base; i++) {
        if (g_more[i].base) continue;
        if (sceKernelGetFreeMemorySize(&info) < 0 || (size_t)info.size_user < size + LEAVE) break;
        const SceUID id = sceKernelAllocMemBlock("tsto_more", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, size, NULL);
        if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0) { base = NULL; break; }
        g_more[i].size = size;
        g_more[i].id = id;
        __atomic_store_n(&g_more[i].base, base, __ATOMIC_RELEASE);
        __atomic_add_fetch(&g_nmore, 1, __ATOMIC_RELEASE);
        LOGI("heap", "%u KB straight from the system, %u MB are left there", (unsigned)(size >> 10), (unsigned)((info.size_user - size) >> 20));
    }
    pthread_mutex_unlock(&g_more_lock);
    return base;
}
size_t plat_memory_size(const void *p) {
    if (!p || ((uintptr_t)p & 0xfff) || !__atomic_load_n(&g_nmore, __ATOMIC_ACQUIRE)) return 0;
    for (int i = 0; i < 16; i++) if (g_more[i].base == p) return g_more[i].size;
    return 0;
}
bool plat_give_memory(void *p) {
    if (!plat_memory_size(p)) return false;
    pthread_mutex_lock(&g_more_lock);
    for (int i = 0; i < 16; i++) if (g_more[i].base == p) {
        g_more[i].base = NULL;
        sceKernelFreeMemBlock(g_more[i].id);
        __atomic_sub_fetch(&g_nmore, 1, __ATOMIC_RELEASE);
        break;
    }
    pthread_mutex_unlock(&g_more_lock);
    return true;
}
