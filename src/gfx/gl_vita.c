// The game's graphics calls that need more than the same call in vitaGL (gl_syms.c has the others, shaders.c the
// shaders), and vitaGL's own messages, which go to our log.
#include "../android/bionic.h"
#include "../core/log.h"
#include "../android/spare.h"
#include "../core/work.h"
#include "../platform/memory.h"
#include "../platform/platform.h"
#include "gl_vita.h"
#include <vitaGL.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

// vitaGL is built with VGL_LOG_FUNCTION=vitagl_log (Makefile): refused calls, messages of the shader compiler, memory
// that ran out. A call that goes wrong does so in every frame, so only the first lines are kept, then one in 10000.
void vitagl_log(const char *format, ...);
void vitagl_log(const char *format, ...) {
    static unsigned lines;
    unsigned n = ++lines;
    if (n > 100 && n % 10000) return;
    char s[600];
    va_list ap;
    va_start(ap, format);
    vsnprintf(s, sizeof s, format, ap);
    va_end(ap);
    size_t len = strlen(s);
    while (len && (s[len - 1] == '\n' || s[len - 1] == '\r')) s[--len] = 0;
    LOGW("vitagl", "%s%s", s, n == 100 ? " (many messages: from now on one in 10000 is kept)" : "");
}

#ifndef GL_SAMPLES
#define GL_SAMPLE_BUFFERS 0x80A8
#define GL_SAMPLES 0x80A9
#endif

// vitaGL has these two without the OES in the name
static void *map_buffer_oes(GLenum target, GLenum access) { return glMapBuffer(target, access); }
static GLboolean unmap_buffer_oes(GLenum target) { return glUnmapBuffer(target); }

// ---- a sharp picture with big buttons ------------------------------------------------------------------------------------
// The game's buttons have a fixed size in its own pixels. To make them bigger the game is told of a smaller screen (menu.c), and up to
// 0.2.9 it also drew that few pixels, which the Vita then stretched: everything was blurred. Everything the game draws is in fractions of its
// screen, except for two things: which part of the screen it draws in, and which part may be drawn on. With those two in real
// pixels it draws the same picture with all the Vita's pixels. (It never draws into anything but the screen.)
static struct { int w, h; } g_game = { 1, 1 }, g_real = { 1, 1 };
static GLint g_viewport[4], g_scissor[4];
static int real(int v, int to, int of) { return (int)((2 * (int64_t)v * to + (v < 0 ? -of : of)) / (2 * of)); }     // rounded
// By their edges, so that two parts side by side still touch
static void with_edges(void (*set)(GLint, GLint, GLsizei, GLsizei), GLint x, GLint y, GLsizei w, GLsizei h) {
    int left = real(x, g_real.w, g_game.w), low = real(y, g_real.h, g_game.h);
    set(left, low, real(x + w, g_real.w, g_game.w) - left, real(y + h, g_real.h, g_game.h) - low);
}
static void viewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    memcpy(g_viewport, (GLint[4]){ x, y, w, h }, sizeof g_viewport);
    with_edges(glViewport, x, y, w, h);
}
static void scissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    memcpy(g_scissor, (GLint[4]){ x, y, w, h }, sizeof g_scissor);
    with_edges(glScissor, x, y, w, h);
}

// ---- memory to spare (android/spare.c) ---------------------------------------------------------------------------------------
// vitaGL's memory is of the kind that the processor's cache leaves out: right for the graphics, but the game's own things are slower to
// read there. In 0.3.3 the biggest town had what it made last in there, which is what it uses in every frame. So a part of the memory that vitaGL
// would take is kept for the game, with the cache (FAST_MB), then comes what the system has left, and only then vitaGL's: main memory
// before video memory. `reserve` MB of each kind stay for the graphics, or a quarter of it when there is no other way: the game doesn't look
// whether it got its memory, so a no is the end of it.
extern void *vgl_memalign(size_t align, size_t n, vglMemType type);          // (vitaGL's mem_utils.h)
extern void vgl_free(void *p);
extern size_t vgl_malloc_usable_size(void *p);
extern vglMemType vgl_mem_get_type_by_addr(void *p);
static struct { SceClibMspace space; uint8_t *from, *to; size_t left; } g_fast;
static pthread_mutex_t g_fast_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_closing;                           // nothing is drawn any more
static size_t g_slow;                            // so much of the game's lies in vitaGL's

void gl_keep_fast(void) {
    void *base = NULL;
    const SceUID id = sceKernelAllocMemBlock("tsto_fast", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW, FAST_MB << 20, NULL);
    if (id < 0 || sceKernelGetMemBlockBase(id, &base) < 0) { LOGW("gl", "no fast memory for the game beside its heap (%#x)", (unsigned)id); return; }
    g_fast.space = sceClibMspaceCreate(base, FAST_MB << 20);
    if (!g_fast.space) return;
    g_fast.from = base;
    g_fast.to = g_fast.from + (FAST_MB << 20);
    g_fast.left = (FAST_MB << 20) - 4096;
}
static bool is_fast(const void *p) { return (const uint8_t *)p >= g_fast.from && (const uint8_t *)p < g_fast.to; }

static void *lend_fast(size_t n, size_t align) {
    void *p = NULL;
    if (!g_fast.space) return NULL;
    pthread_mutex_lock(&g_fast_lock);
    if ((p = sceClibMspaceMemalign(g_fast.space, align < 16 ? 16 : align, n))) g_fast.left -= sceClibMspaceMallocUsableSize(p);
    pthread_mutex_unlock(&g_fast_lock);
    return p;
}
static void *lend(size_t n, size_t align) {
    void *p = lend_fast(n, align);
    if (!p && align <= 4096) p = plat_more_memory(n);
    if (p) return p;
    static const struct { vglMemType type; unsigned reserve; } from[] = { { VGL_MEM_PHYCONT, 1 }, { VGL_MEM_RAM, 2 }, { VGL_MEM_VRAM, 12 } };
    for (int i = 0; i < 6; i++) {
        const vglMemType type = from[i % 3].type;
        const size_t reserve = g_closing ? 0 : ((size_t)from[i % 3].reserve << 20) / (i < 3 ? 1 : 4);
        p = vglMemFree(type) >= n + reserve ? vgl_memalign(align, n, type) : NULL;
        if (!p) continue;
        __atomic_add_fetch(&g_slow, vgl_malloc_usable_size(p), __ATOMIC_RELAXED);
        return p;
    }
    return NULL;
}
static void *only_slow(size_t n) {
    enum { STAYS_MB = 14 };
    void *p = vglMemFree(VGL_MEM_VRAM) >= n + ((size_t)STAYS_MB << 20) ? vgl_memalign(16, n, VGL_MEM_VRAM) : NULL;
    if (p) __atomic_add_fetch(&g_slow, vgl_malloc_usable_size(p), __ATOMIC_RELAXED);
    return p;
}
static bool is_vgl(void *p) { const vglMemType t = vgl_mem_get_type_by_addr(p); return t == VGL_MEM_PHYCONT || t == VGL_MEM_RAM || t == VGL_MEM_VRAM; }
static size_t lent_size(void *p) {
    if (is_fast(p)) return sceClibMspaceMallocUsableSize(p);
    const size_t more = plat_memory_size(p);
    return more ? more : is_vgl(p) ? vgl_malloc_usable_size(p) : 0;
}
static void give_back(void *p) {
    if (is_fast(p)) {
        pthread_mutex_lock(&g_fast_lock);
        g_fast.left += sceClibMspaceMallocUsableSize(p);
        sceClibMspaceFree(g_fast.space, p);
        pthread_mutex_unlock(&g_fast_lock);
        return;
    }
    if (plat_give_memory(p)) return;
    __atomic_sub_fetch(&g_slow, vgl_malloc_usable_size(p), __ATOMIC_RELAXED);
    vgl_free(p);
}

static size_t left(void) { return vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT); }
size_t gl_fast_left(void) { return g_fast.left; }
size_t gl_slow_used(void) { return __atomic_load_n(&g_slow, __ATOMIC_RELAXED); }
static void tell(char *text, size_t n) {
    snprintf(text, n, "free: fast %u KB, video %u KB, main %u KB, the rest %u KB", (unsigned)(g_fast.left >> 10), (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 10),
             (unsigned)(vglMemFree(VGL_MEM_RAM) >> 10), (unsigned)(vglMemFree(VGL_MEM_PHYCONT) >> 10));
}
bool vgl_out_of_memory(void);                    // vitaGL asks this before it leaves a picture without memory (gpu_utils.c)
bool vgl_out_of_memory(void) { return spare_empty(); }

void gl_screen(int game_w, int game_h, int w, int h) {
    spare_provide((Spare){ lend, give_back, lent_size, tell, left, lend_fast, only_slow });
    g_game.w = game_w;
    g_game.h = game_h;
    g_real.w = w;
    g_real.h = h;
    viewport(0, 0, game_w, game_h);
    scissor(0, 0, game_w, game_h);
}

// vitaGL answers a question it doesn't know with an error and leaves the number as it was, which is whatever the game
// had on its stack. The game asks for the samples per pixel: there is one, so no multisampling.
static void get_integer(GLenum what, GLint *out) {
    if (what == GL_SAMPLES || what == GL_SAMPLE_BUFFERS) *out = 0;
    else if (what == GL_VIEWPORT) memcpy(out, g_viewport, sizeof g_viewport);
    else if (what == GL_SCISSOR_BOX) memcpy(out, g_scissor, sizeof g_scissor);
    else glGetIntegerv(what, out);
}

static void validate_program(GLuint p) { (void)p; }    // vitaGL has none; the game ignores the result

// ---- the game's pictures -------------------------------------------------------------------------------------------------
// Counted, with what they take: on the Vita their memory runs out first. A picture without memory stays away in the game
// (a building that isn't there), so that is told in the log.
enum { PICTURES = 4096 };
static uint32_t g_bytes[PICTURES];
static PictureCount g_pictures;

PictureCount gl_pictures(void) { return g_pictures; }

static unsigned bytes_per_pixel(GLenum format, GLenum type) {
    if (type == GL_UNSIGNED_SHORT_4_4_4_4 || type == GL_UNSIGNED_SHORT_5_5_5_1 || type == GL_UNSIGNED_SHORT_5_6_5) return 2;
    return format == GL_RGBA ? 4 : format == GL_RGB ? 3 : format == GL_LUMINANCE_ALPHA ? 2 : 1;
}
static void set_bytes(GLint id, uint32_t bytes) {
    if (id <= 0 || id >= PICTURES) return;
    g_pictures.count += (g_bytes[id] == 0 && bytes) - (g_bytes[id] && !bytes);
    g_pictures.bytes += bytes - g_bytes[id];
    if (g_pictures.bytes > g_pictures.most) g_pictures.most = g_pictures.bytes;
    g_bytes[id] = bytes;
}
static void tex_image(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *data) {
    if (g_closing) return;
    uint64_t begun = work_begin();
    uint32_t bytes = (uint32_t)w * (uint32_t)h * bytes_per_pixel(format, type);
    GLint id = 0;
    glTexImage2D(target, level, internal, w, h, border, format, type, data);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &id);
    if (!level) set_bytes(id, bytes);
    work_end(WORK_PICTURES, begun, bytes);
    LOGD("gl", "picture %d: %dx%d, format %#x/%#x, %u KB; all %u: %u KB", id, w, h, format, type, bytes >> 10, g_pictures.count, g_pictures.bytes >> 10);
}
static void tex_sub_image(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    if (g_closing) return;
    uint64_t begun = work_begin();
    uint32_t bytes = (uint32_t)w * (uint32_t)h * bytes_per_pixel(format, type);
    glTexSubImage2D(target, level, x, y, w, h, format, type, data);
    work_end(WORK_PICTURES, begun, bytes);
    GLint id = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &id);
    LOGD("gl", "picture %d: %dx%d at %d,%d, format %#x/%#x", id, w, h, x, y, format, type);
}
static void delete_textures(GLsizei n, const GLuint *ids) {
    if (g_closing) return;
    for (GLsizei i = 0; i < n; i++) set_bytes((GLint)ids[i], 0);
    glDeleteTextures(n, ids);
}
// The last save of a big town: to send it the game reads the whole of it into memory once more. In a town that has all memory in use there is none for
// that, and what was done since the save before was lost (0.3.4). Nothing is drawn any more by then, so the pictures can go: up to 88 MB.
extern void drain_garbage_collector(void);       // (vitaGL's shared.h: what was deleted is given back now, not some frames later)
void gl_let_go(void) {
    const unsigned mb = g_pictures.bytes >> 20;
    g_closing = true;
    glFinish();
    for (GLuint id = 1; id < PICTURES; id++) if (g_bytes[id]) { set_bytes((GLint)id, 0); glDeleteTextures(1, &id); }
    drain_garbage_collector();
    char text[160];
    tell(text, sizeof text);
    LOGI("gl", "%u MB of pictures let go for the last save (%s)", mb, text);
}

const SymEntry g_gl_vita_syms[] = {
    SYM_AS("glTexImage2D", tex_image),
    SYM_AS("glTexSubImage2D", tex_sub_image),
    SYM_AS("glDeleteTextures", delete_textures),
    SYM_AS("glGetIntegerv", get_integer),
    SYM_AS("glViewport", viewport),
    SYM_AS("glScissor", scissor),
    SYM_AS("glValidateProgram", validate_program),
    SYM_AS("glMapBufferOES", map_buffer_oes),
    SYM_AS("glUnmapBufferOES", unmap_buffer_oes),
    SYM_END
};
