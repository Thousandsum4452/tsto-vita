// The game's graphics calls that need more than the same call in vitaGL (gl_syms.c has the others, shaders.c the
// shaders), and vitaGL's own messages, which go to our log.
#include "../android/bionic.h"
#include "../core/log.h"
#include "../android/spare.h"
#include "../core/work.h"
#include "../platform/memory.h"
#include "../platform/platform.h"
#include "gl_vita.h"
#include "batch.h"
#include <zlib.h>
#include <stdlib.h>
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
static struct { SceClibMspace space; uint8_t *from, *to; size_t used; } g_fast;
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
}
static bool is_fast(const void *p) { return (const uint8_t *)p >= g_fast.from && (const uint8_t *)p < g_fast.to; }

static void *lend_fast(size_t n, size_t align) {
    void *p = NULL;
    if (!g_fast.space) return NULL;
    pthread_mutex_lock(&g_fast_lock);
    if ((p = sceClibMspaceMemalign(g_fast.space, align < 16 ? 16 : align, n))) g_fast.used += sceClibMspaceMallocUsableSize(p);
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
    enum { STAYS_MB = 8 };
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
        g_fast.used -= sceClibMspaceMallocUsableSize(p);
        sceClibMspaceFree(g_fast.space, p);
        pthread_mutex_unlock(&g_fast_lock);
        return;
    }
    if (plat_give_memory(p)) return;
    __atomic_sub_fetch(&g_slow, vgl_malloc_usable_size(p), __ATOMIC_RELAXED);
    vgl_free(p);
}

static size_t left(void) { return vglMemFree(VGL_MEM_VRAM) + vglMemFree(VGL_MEM_RAM) + vglMemFree(VGL_MEM_PHYCONT); }
size_t gl_fast_left(void) {                      // (what the space keeps for itself is in it too, so it can't all be had)
    const size_t all = g_fast.space ? (FAST_MB << 20) - 4096 : 0;
    return g_fast.used < all ? all - g_fast.used : 0;
}
size_t gl_slow_used(void) { return __atomic_load_n(&g_slow, __ATOMIC_RELAXED); }
static void tell(char *text, size_t n) {
    snprintf(text, n, "free: fast %u KB, video %u KB, main %u KB, the rest %u KB", (unsigned)(gl_fast_left() >> 10), (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 10),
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

// ---- a picture of the screen ----------------------------------------------------------------------------------------------
// For the camera in the game. On Android its Java side reads the screen and writes a PNG, once for every part of the town; the game
// puts the parts together. It waits for them for ever (up to 0.4.9 nothing was written).
static void png_part(FILE *f, const char *name, const uint8_t *data, uint32_t n) {
    uint8_t four[4] = { (uint8_t)(n >> 24), (uint8_t)(n >> 16), (uint8_t)(n >> 8), (uint8_t)n };
    uLong sum = crc32(0, (const Bytef *)name, 4);
    fwrite(four, 1, 4, f);
    fwrite(name, 1, 4, f);
    if (n) { fwrite(data, 1, n, f); sum = crc32(sum, data, n); }
    for (int i = 0; i < 4; i++) four[i] = (uint8_t)(sum >> (24 - 8 * i));
    fwrite(four, 1, 4, f);
}
bool gl_save_screen(const char *path) {
    batch_draw_directly("a photo");              // (else there is nothing on the screen yet)
    // Half the game's screen in each direction: a big town is some 180 of these, and whole they make a picture of 95 million dots,
    // which takes minutes to put together and which nothing on the Vita shows
    const int w = g_game.w / 2, h = g_game.h / 2, from_w = g_real.w, from_h = g_real.h;
    const size_t line = (size_t)w * 3 + 1;                                        // (a PNG's line starts with the way it is filtered)
    uLongf packed = compressBound((uLong)(line * (size_t)h));
    uint8_t *pixels = malloc((size_t)from_w * (size_t)from_h * 4), *rows = malloc(line * (size_t)h), *data = malloc(packed);
    bool ok = !g_closing && pixels && rows && data;
    if (ok) {
        glReadPixels(0, 0, from_w, from_h, GL_RGBA, GL_UNSIGNED_BYTE, pixels);   // the lowest line first
        for (int y = 0; y < h; y++) {
            uint8_t *to = rows + line * (size_t)y;
            *to++ = 0;
            const int low = from_h - 1 - (2 * y + 1) * from_h / (2 * h);
            for (int x = 0; x < w; x++, to += 3) {                                 // four dots make one
                const int left = (2 * x + 1) * from_w / (2 * w) - 1;
                const uint8_t *a = pixels + ((size_t)(low > 0 ? low - 1 : 0) * (size_t)from_w + (size_t)(left > 0 ? left : 0)) * 4;
                const uint8_t *b = a + (size_t)from_w * 4;
                for (int c = 0; c < 3; c++) to[c] = (uint8_t)((a[c] + a[c + 4] + b[c] + b[c + 4] + 2) / 4);
            }
        }
        ok = compress2(data, &packed, rows, (uLong)(line * (size_t)h), 1) == Z_OK;
    }
    FILE *f = ok ? fopen(path, "wb") : NULL;
    if (f) {
        const uint8_t head[13] = { 0, 0, (uint8_t)(w >> 8), (uint8_t)w, 0, 0, (uint8_t)(h >> 8), (uint8_t)h, 8, 2, 0, 0, 0 };   // 8 bits, colours
        fwrite("\x89PNG\r\n\x1a\n", 1, 8, f);
        png_part(f, "IHDR", head, sizeof head);
        png_part(f, "IDAT", data, (uint32_t)packed);
        png_part(f, "IEND", NULL, 0);
        ok = !ferror(f);
        ok = !fclose(f) && ok;
    }
    free(pixels);
    free(rows);
    free(data);
    if (!f || !ok) LOGW("gl", "no picture of the screen could be written");
    return f && ok;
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
// ---- the sheet of icons, sharper ----------------------------------------------------------------------------------------------
enum { SHEET = 1024 };
static uint32_t g_sharpen;
uint32_t gl_picture_key(const void *dots, size_t bytes) {
    uint32_t key = 2166136261u;                                              // every 16th word is enough to know it again
    for (size_t i = 0; i + 4 <= bytes; i += 64) { uint32_t w; memcpy(&w, (const uint8_t *)dots + i, 4); key = (key ^ w) * 16777619u; }
    return key;
}
void gl_sharpen(uint32_t key) { g_sharpen = key; }
// Each of the four parts of a dot (4 bits each, the last one is how solid it is) is moved away from the mean of the dots around it.
// Dots that are not there at all have no colour of their own and are left out of that mean
static uint16_t *sharpened(const uint16_t *from) {
    uint16_t *to = malloc((size_t)SHEET * SHEET * 2);
    if (!to) return NULL;
    memcpy(to, from, (size_t)SHEET * SHEET * 2);
    for (int y = 1; y < SHEET - 1; y++) for (int x = 1; x < SHEET - 1; x++) {
        const uint16_t *at = from + y * SHEET + x;
        const uint16_t around[8] = { at[-SHEET - 1], at[-SHEET], at[-SHEET + 1], at[-1], at[1], at[SHEET - 1], at[SHEET], at[SHEET + 1] };
        static const int weight[8] = { 1, 2, 1, 2, 2, 1, 2, 1 };
        const int me = *at;
        int out = 0;
        for (int shift = 0; shift < 16; shift += 4) {
            const int v = me >> shift & 15;
            int sum = 4 * v;
            for (int i = 0; i < 8; i++) sum += weight[i] * ((shift && !(around[i] & 15)) ? v : around[i] >> shift & 15);
            int n = (160 * v + 9 * (16 * v - sum) + 80) / 160;                  // nine tenths of the difference
            n = n < 0 ? 0 : n > 15 ? 15 : n;
            out |= n << shift;
        }
        to[y * SHEET + x] = (uint16_t)out;
    }
    return to;
}

enum { SWAPS = 48 };
static struct { uint32_t key; int w, h; GlMake make; } g_swaps[SWAPS];
static int g_swaps_n;
void gl_replace(uint32_t key, int w, int h, GlMake make) {
    if (g_swaps_n >= SWAPS) return;
    g_swaps[g_swaps_n].key = key;
    g_swaps[g_swaps_n].w = w;
    g_swaps[g_swaps_n].h = h;
    g_swaps[g_swaps_n++].make = make;
}
static void *replaced(int w, int h, GLenum type, const void *data, uint32_t bytes) {
    uint32_t key = 0;
    for (int i = 0; i < g_swaps_n; i++) {
        if (g_swaps[i].w != w || g_swaps[i].h != h) continue;
        if (!key) key = gl_picture_key(data, bytes);
        if (g_swaps[i].key != key) continue;
        void *to = calloc(1, bytes);
        if (to && g_swaps[i].make && !g_swaps[i].make(data, to, w, h, type != GL_UNSIGNED_BYTE)) { free(to); to = NULL; }
        return to;
    }
    return NULL;
}

static bool g_squeezes;
void gl_squeeze(bool on) { g_squeezes = on; }
bool gl_squeezes(void) { return g_squeezes; }
static uint32_t g_squeezed[PICTURES / 32];
bool gl_is_squeezed(unsigned texture) { return texture < PICTURES && g_squeezed[texture / 32] >> texture % 32 & 1; }
static void note_squeezed(GLint id, bool is) { if (id > 0 && id < PICTURES) g_squeezed[id / 32] = (g_squeezed[id / 32] & ~(1u << id % 32)) | (uint32_t)is << id % 32; }
static void tex_image(GLenum target, GLint level, GLint internal, GLsizei w, GLsizei h, GLint border, GLenum format, GLenum type, const void *data) {
    if (g_closing) return;
    uint64_t begun = work_begin();
    uint32_t bytes = (uint32_t)w * (uint32_t)h * bytes_per_pixel(format, type);
    GLint id = 0;
    uint16_t *sharp = NULL;
    if (g_sharpen && data && !level && w == SHEET && h == SHEET && type == GL_UNSIGNED_SHORT_4_4_4_4 && gl_picture_key(data, bytes) == g_sharpen) {
        sharp = sharpened(data);
        if (sharp) LOGI("gl", "the sheet of icons is drawn sharper");
    }
    void *other = data && !level && format == GL_RGBA && g_swaps_n ? replaced(w, h, type, data, bytes) : NULL;
    const bool squeezed = g_squeezes && !data && !level && target == GL_TEXTURE_2D && w == GL_SQUEEZED_SIDE && h == GL_SQUEEZED_SIDE && type == GL_UNSIGNED_SHORT_4_4_4_4;
    if (squeezed) {
        bytes = (uint32_t)w * (uint32_t)h;
        glCompressedTexImage2D(target, 0, GL_COMPRESSED_RGBA_S3TC_DXT5_EXT, w, h, 0, (GLsizei)bytes, NULL);
    } else glTexImage2D(target, level, internal, w, h, border, format, type, other ? other : sharp ? sharp : data);
    free(other);
    free(sharp);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &id);
    if (!level) { set_bytes(id, bytes); note_squeezed(id, squeezed); }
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
    for (GLsizei i = 0; i < n; i++) { set_bytes((GLint)ids[i], 0); note_squeezed((GLint)ids[i], false); }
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
