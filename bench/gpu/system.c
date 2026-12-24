// The real vitaGL on the PC bench, part 1: the system under it.
//
// With GPU=1 bench/run.sh links libs/vitaGL, the same source that goes into the app, instead of the fake graphics
// (src/platform/bench/fake_gl.c). These files stand in for what it calls on a Vita:
//   system.c     memory blocks with the Vita's limits, vitaGL's memory pools, threads, the display
//   gxm.c        the graphics library (SceGxm): state, programs, and checks of everything that is drawn
//   compiler.c   the shader compiler: reads what a shader needs from its text, no machine code
//   draw.c       draws a frame into a picture when one is asked for
// They are strict where the console would crash or draw nothing: such a thing is a line with "[gpu]" in run.out.
#include "gpu.h"
#include "../../src/platform/memory.h"
#include <math.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <malloc.h>
#include <psp2/appmgr.h>
#include <psp2/common_dialog.h>
#include <psp2/display.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/dmac.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/rtc.h>
#include <psp2/sharedfb.h>

unsigned g_gpu_problems;
void matmul4_neon(float[16], float[16], float[16]);
void normalize3_neon(float[3], float[3]);
void normalize4_neon(float[4], float[4]);
void sincosf_c(float, float[2]);
float tanf_neon_hfp(float);

// A problem that matters on the console. The same kind (the text's first 24 letters) is told five times at most.
void gpu_problem(const char *format, ...) {
    static struct { char kind[25]; unsigned n; } seen[64];
    char s[400];
    va_list ap;
    va_start(ap, format);
    vsnprintf(s, sizeof s, format, ap);
    va_end(ap);
    __atomic_add_fetch(&g_gpu_problems, 1, __ATOMIC_RELAXED);
    int i = 0;
    while (i < 63 && seen[i].kind[0] && strncmp(seen[i].kind, s, 24)) i++;
    snprintf(seen[i].kind, sizeof seen[i].kind, "%.24s", s);
    if (seen[i].n++ < 5) { printf("[gpu] PROBLEM: %s\n", s); fflush(stdout); }
}

// ---- memory blocks --------------------------------------------------------------------------------------------
// What is free when the graphics start, from the 0.2.9 log of a real Vita with its heap of 240 MB: main 80 MB, video 110 MB, phycont 26 MB.
// The video memory is 112 MB while the text screen isn't there, and a block has to lie in one piece: what is given back in the middle is a
// hole that a big block can't use.
typedef struct { char *base; size_t size; int kind; size_t at; } MemBlock;
enum { MAIN, VIDEO, PHYCONT, KINDS };
static const size_t k_video = 112u << 20;
static size_t g_free[KINDS] = { (80u + 240 - HEAP_MB) << 20, 112u << 20, 26u << 20 };
static MemBlock g_blocks[64];
static int g_nblocks;

static int kind_of(SceKernelMemBlockType t) {
    if (t == SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW) return VIDEO;
    if (t == SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW || t == SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_NC_RW) return PHYCONT;
    return MAIN;
}

// The first place in the video memory where so much is free
static bool video_place(size_t size, size_t *at) {
    *at = 0;
    for (bool moved = true; moved;) {
        moved = false;
        for (int i = 0; i < g_nblocks; i++) {
            const MemBlock *b = &g_blocks[i];
            if (b->kind == VIDEO && b->size && *at < b->at + b->size && b->at < *at + size) { *at = b->at + b->size; moved = true; }
        }
    }
    return *at + size <= k_video;
}

SceUID sceKernelAllocMemBlock(const char *name, SceKernelMemBlockType type, SceSize size, SceKernelAllocMemBlockOpt *opt) {
    (void)opt;
    int k = kind_of(type);
    if (size > g_free[k] || g_nblocks == 64) { gpu_problem("no %u KB of memory for %s", (unsigned)(size >> 10), name); return (SceUID)0x80024302; }
    size_t at = 0;
    if (k == VIDEO && !video_place(size, &at)) { printf("[gpu] no %u KB of video memory in one piece for %s\n", (unsigned)(size >> 10), name); return (SceUID)0x80024302; }
    void *p = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p == MAP_FAILED) { gpu_problem("mmap of %u KB", (unsigned)(size >> 10)); return (SceUID)0x80024302; }
    g_free[k] -= size;
    g_blocks[g_nblocks] = (MemBlock){ p, size, k, at };
    return 0x1000 + g_nblocks++;
}
int sceKernelFreeMemBlock(SceUID uid) {
    if (uid < 0x1000 || uid >= 0x1000 + g_nblocks || !g_blocks[uid - 0x1000].size) return -1;
    MemBlock *b = &g_blocks[uid - 0x1000];
    munmap(b->base, b->size);
    g_free[b->kind] += b->size;
    b->size = 0;
    return 0;
}
int sceKernelGetMemBlockBase(SceUID uid, void **base) {
    if (uid < 0x1000 || uid >= 0x1000 + g_nblocks) return -1;
    *base = g_blocks[uid - 0x1000].base;
    return 0;
}
int sceKernelGetFreeMemorySize(SceKernelFreeMemorySizeInfo *info) {
    info->size_user = (int)g_free[MAIN];
    info->size_cdram = (int)g_free[VIDEO];
    info->size_phycont = (int)g_free[PHYCONT];
    return 0;
}
// vitaGL asks this for the C heap, to know its own pools from everything else
int sceKernelGetMemBlockInfoByAddr(void *addr, SceKernelMemBlockInfo *info) {
    (void)addr;
    info->mappedBase = (void *)0x10000;
    info->mappedSize = 0xfffe0000u;
    return 0;
}
int sceAppMgrGetBudgetInfo(SceAppMgrBudgetInfo *info) { (void)info; return -1; }     // an ordinary app

// ---- the pools (mspace) ------------------------------------------------------------------------------------------
// Blocks follow each other: a 16-byte head, then the data. Free neighbours are joined while looking for room.
typedef struct { uint32_t size, used, asked, magic; } Head;
typedef struct { char *start, *end; size_t in_use; } Pool;
#define MAGIC 0x506f6f6cu
static Pool g_pools[8];
static int g_npools;
static pthread_mutex_t g_pool_mtx = PTHREAD_MUTEX_INITIALIZER;

SceClibMspace sceClibMspaceCreate(void *base, SceSize size) {
    Pool *p = &g_pools[g_npools++];
    p->start = base;
    p->end = p->start + (size & ~15u);
    *(Head *)p->start = (Head){ (uint32_t)(p->end - p->start), 0, 0, MAGIC };
    return p;
}

static void *take(Pool *p, size_t align, size_t n) {
    size_t want = ((n + 15) & ~(size_t)15) + sizeof(Head);
    if (align < 16) align = 16;
    pthread_mutex_lock(&g_pool_mtx);
    void *r = NULL;
    for (char *at = p->start; at < p->end;) {
        Head *h = (Head *)at;
        if (h->magic != MAGIC) { gpu_problem("something wrote over the memory pools at %p", (void *)h); break; }
        if (!h->used) {
            for (Head *next = (Head *)(at + h->size); (char *)next < p->end && !next->used && next->magic == MAGIC; next = (Head *)(at + h->size))
                h->size += next->size;
            char *data = (char *)(((uintptr_t)at + sizeof(Head) + align - 1) & ~(uintptr_t)(align - 1));
            while (data - sizeof(Head) != at && data - sizeof(Head) - at < 32) data += align;
            size_t skip = (size_t)(data - sizeof(Head) - at);
            if (skip + want <= h->size) {
                uint32_t whole = h->size;
                if (skip) { h->size = (uint32_t)skip; h = (Head *)(at + skip); }
                size_t rest = whole - skip - want;
                if (rest >= 32) *(Head *)((char *)h + want) = (Head){ (uint32_t)rest, 0, 0, MAGIC };
                else want += rest;
                *h = (Head){ (uint32_t)want, 1, (uint32_t)n, MAGIC };
                p->in_use += want;
                r = data;
                break;
            }
        }
        at += h->size;
    }
    pthread_mutex_unlock(&g_pool_mtx);
    return r;
}

void *sceClibMspaceMalloc(SceClibMspace s, SceSize n) { return take(s, 16, n); }
void *sceClibMspaceMemalign(SceClibMspace s, SceSize align, SceSize n) { return take(s, align, n); }
void *sceClibMspaceCalloc(SceClibMspace s, SceSize a, SceSize b) {
    void *r = take(s, 16, a * b);
    if (r) memset(r, 0, a * b);
    return r;
}
SceSize sceClibMspaceMallocUsableSize(void *p) { return ((Head *)p)[-1].size - sizeof(Head); }
void sceClibMspaceFree(SceClibMspace s, void *ptr) {
    Pool *p = s;
    if (!ptr) return;
    Head *h = (Head *)ptr - 1;
    pthread_mutex_lock(&g_pool_mtx);
    if (h->magic != MAGIC || !h->used) gpu_problem("a block of the memory pools is freed twice, or was never one: %p", ptr);
    else {                                       // (as the Vita's: where its free blocks are is noted down in the blocks themselves)
        h->used = 0;
        p->in_use -= h->size;
        for (uint32_t *note = ptr, i = 0; i < 6 && (i + 1) * 4 <= h->size - sizeof(Head); i++) note[i] = 0x6a123450u;
    }
    pthread_mutex_unlock(&g_pool_mtx);
}
void *sceClibMspaceRealloc(SceClibMspace s, void *ptr, SceSize n) {
    if (!ptr) return take(s, 16, n);
    size_t have = sceClibMspaceMallocUsableSize(ptr);
    if (n <= have) return ptr;
    void *r = take(s, 16, n);
    if (r) { memcpy(r, ptr, have); sceClibMspaceFree(s, ptr); }
    return r;
}
void sceClibMspaceMallocStats(SceClibMspace s, SceClibMspaceStats *st) {
    Pool *p = s;
    memset(st, 0, sizeof *st);
    st->capacity = (SceSize)(p->end - p->start);
    st->current_in_use = p->in_use;
}

// Is [ptr, ptr + n) inside one block that vitaGL took from its pools (so: memory the graphics chip can read)?
// 0 yes, 1 it runs past the end of its block, 2 it isn't in a pool at all
int gpu_memory_ok(const void *ptr, size_t n) {
    const char *a = ptr;
    for (int i = 0; i < g_npools; i++) {
        Pool *p = &g_pools[i];
        if (a < p->start || a >= p->end) continue;
        static struct { const char *from, *to; } last[8];         // the block found last time: usually the same one
        if (a < last[i].from || a >= last[i].to || !((const Head *)(last[i].from - sizeof(Head)))->used) {
            pthread_mutex_lock(&g_pool_mtx);
            for (char *at = p->start; at < p->end; at += ((Head *)at)->size)
                if (a < at + ((Head *)at)->size) {
                    last[i].from = at + sizeof(Head);
                    last[i].to = last[i].from + (((Head *)at)->used ? ((Head *)at)->asked : 0);
                    break;
                }
            pthread_mutex_unlock(&g_pool_mtx);
        }
        return a >= last[i].from && a + n <= last[i].to ? 0 : 1;
    }
    return 2;
}

// ---- small functions -----------------------------------------------------------------------------------------------
void *sceClibMemcpy(void *d, const void *s, SceSize n) { return memcpy(d, s, n); }
void *sceClibMemmove(void *d, const void *s, SceSize n) { return memmove(d, s, n); }
void *sceClibMemset(void *d, int c, SceSize n) { return memset(d, c, n); }
SceInt32 sceClibMemcmp(const void *a, const void *b, SceSize n) { return memcmp(a, b, n); }
int sceDmacMemcpy(void *d, const void *s, SceSize n) { memcpy(d, s, n); return 0; }
int sceClibPrintf(const char *format, ...) { (void)format; return 0; }
SceUID sceIoOpen(const char *path, int flags, SceMode mode) { (void)path; (void)flags; (void)mode; return -1; }   // no cache folder
int sceIoClose(SceUID fd) { (void)fd; return -1; }
SceSSize sceIoRead(SceUID fd, void *buf, SceSize n) { (void)fd; (void)buf; (void)n; return -1; }
SceSSize sceIoWrite(SceUID fd, const void *buf, SceSize n) { (void)fd; (void)buf; (void)n; return -1; }
SceOff sceIoLseek(SceUID fd, SceOff offset, int whence) { (void)fd; (void)offset; (void)whence; return -1; }
int sceIoMkdir(const char *path, SceMode mode) { (void)path; (void)mode; return 0; }
unsigned int sceRtcGetTickResolution(void) { return 1000000; }
int sceRtcGetCurrentTick(SceRtcTick *t) {
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    t->tick = (SceUInt64)now.tv_sec * 1000000 + (SceUInt64)now.tv_nsec / 1000;
    return 0;
}
int sceCommonDialogUpdate(const SceCommonDialogUpdateParam *p) { (void)p; return 0; }
SceUID _sceSharedFbOpen(int index, int sysver) { (void)index; (void)sysver; return -1; }
int sceSharedFbBegin(SceUID id, SceSharedFbInfo *info) { (void)id; (void)info; return -1; }
int sceSharedFbEnd(SceUID id) { (void)id; return -1; }
int sceSharedFbGetInfo(SceUID id, SceSharedFbInfo *info) { (void)id; (void)info; return -1; }
int sceSharedFbClose(SceUID id) { (void)id; return -1; }

// Five functions of the math_neon library, for vitaGL's own matrices (the game brings its matrices itself)
void matmul4_neon(float a[16], float b[16], float d[16]) {
    float r[16];
    for (int c = 0; c < 4; c++) for (int i = 0; i < 4; i++) r[c * 4 + i] = a[i] * b[c * 4] + a[4 + i] * b[c * 4 + 1] + a[8 + i] * b[c * 4 + 2] + a[12 + i] * b[c * 4 + 3];
    memcpy(d, r, sizeof r);
}
static void normalize_n(const float *v, float *d, int n) {
    float l = 0;
    for (int i = 0; i < n; i++) l += v[i] * v[i];
    l = l > 0 ? 1 / sqrtf(l) : 0;
    for (int i = 0; i < n; i++) d[i] = v[i] * l;
}
void normalize3_neon(float v[3], float d[3]) { normalize_n(v, d, 3); }
void normalize4_neon(float v[4], float d[4]) { normalize_n(v, d, 4); }
void sincosf_c(float x, float r[2]) { r[0] = sinf(x); r[1] = cosf(x); }
float tanf_neon_hfp(float x) { return tanf(x); }

// ---- threads and semaphores (vitaGL has one thread that frees what the chip no longer uses) -----------------------------
static struct { pthread_mutex_t m; pthread_cond_t c; int value; } g_sema[16];
static int g_nsema;
SceUID sceKernelCreateSema(const char *name, SceUInt attr, int value, int most, SceKernelSemaOptParam *opt) {
    (void)name; (void)attr; (void)most; (void)opt;
    pthread_mutex_init(&g_sema[g_nsema].m, NULL);
    pthread_cond_init(&g_sema[g_nsema].c, NULL);
    g_sema[g_nsema].value = value;
    return 0x2000 + g_nsema++;
}
int sceKernelSignalSema(SceUID id, int n) {
    id -= 0x2000;
    pthread_mutex_lock(&g_sema[id].m);
    g_sema[id].value += n;
    pthread_cond_broadcast(&g_sema[id].c);
    pthread_mutex_unlock(&g_sema[id].m);
    return 0;
}
int sceKernelWaitSema(SceUID id, int n, SceUInt *timeout) {
    (void)timeout;
    id -= 0x2000;
    pthread_mutex_lock(&g_sema[id].m);
    while (g_sema[id].value < n) pthread_cond_wait(&g_sema[id].c, &g_sema[id].m);
    g_sema[id].value -= n;
    pthread_mutex_unlock(&g_sema[id].m);
    return 0;
}
static struct { SceKernelThreadEntry entry; unsigned n; void *arg; } g_thread[8];
static int g_nthreads;
static void *thread_main(void *p) { int i = (int)(intptr_t)p; g_thread[i].entry(g_thread[i].n, g_thread[i].arg); return NULL; }
SceUID sceKernelCreateThread(const char *name, SceKernelThreadEntry entry, int priority, SceSize stack, SceUInt attr, int cpus, const SceKernelThreadOptParam *opt) {
    (void)name; (void)priority; (void)stack; (void)attr; (void)cpus; (void)opt;
    g_thread[g_nthreads].entry = entry;
    return 0x3000 + g_nthreads++;
}
int sceKernelStartThread(SceUID id, SceSize n, void *arg) {
    pthread_t t;
    id -= 0x3000;
    g_thread[id].n = n;
    g_thread[id].arg = arg;
    return pthread_create(&t, NULL, thread_main, (void *)(intptr_t)id) ? -1 : pthread_detach(t);
}
int sceKernelExitDeleteThread(int status) { (void)status; return 0; }

// ---- the display ------------------------------------------------------------------------------------------------------
int sceDisplayGetMaximumFrameBufResolution(int *w, int *h) { *w = 960; *h = 544; return 0; }
int sceDisplayWaitVblankStartMulti(unsigned int n) { (void)n; return 0; }
void bench_display_set(const SceDisplayFrameBuf *fb) __attribute__((weak));      // console.c
int sceDisplaySetFrameBuf(const SceDisplayFrameBuf *fb, SceDisplaySetBufSync sync) {
    (void)sync;
    if (bench_display_set) bench_display_set(fb);
    gpu_frame_shown(fb->base, fb->width, fb->height, fb->pitch);
    return 0;
}
