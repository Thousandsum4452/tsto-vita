// The real vitaGL on the PC bench, part 2: the graphics library (SceGxm). It keeps what is set, checks everything that
// is drawn against what the console's chip needs, and lets draw.c make a picture of a frame when one is wanted.
#include "gpu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

GpuStats g_gpu;
static DrawState g_s;
static bool g_in_scene;
static SceGxmDisplayQueueCallback *g_show;
static unsigned g_show_size;
static volatile unsigned g_notifications[512];
static unsigned g_behind;                         // the frame that is put together now, of those below
static bool g_later;                              // BENCH_BEHIND=1: is what the chip reads still there two frames later?
static int g_dummy;                               // what the objects without content point to

// ---- start, memory, scenes ------------------------------------------------------------------------------------------
int sceGxmVshInitialize(const SceGxmInitializeParams *p) { g_later = getenv("BENCH_BEHIND") != NULL; g_show = p->displayQueueCallback; g_show_size = p->displayQueueCallbackDataSize; return 0; }
int sceGxmMapMemory(void *base, SceSize size, SceGxmMemoryAttribFlags attr) { (void)base; (void)size; (void)attr; return 0; }
int sceGxmMapVertexUsseMemory(void *base, SceSize size, unsigned int *offset) { (void)base; (void)size; *offset = 0; return 0; }
int sceGxmMapFragmentUsseMemory(void *base, SceSize size, unsigned int *offset) { (void)base; (void)size; *offset = 0; return 0; }
int sceGxmUnmapVertexUsseMemory(void *base) { (void)base; return 0; }
int sceGxmUnmapFragmentUsseMemory(void *base) { (void)base; return 0; }
int sceGxmCreateContext(const SceGxmContextParams *p, SceGxmContext **c) { (void)p; *c = (SceGxmContext *)&g_dummy; return 0; }
int sceGxmCreateRenderTarget(const SceGxmRenderTargetParams *p, SceGxmRenderTarget **t) { (void)p; *t = (SceGxmRenderTarget *)&g_dummy; return 0; }
int sceGxmDestroyRenderTarget(SceGxmRenderTarget *t) { (void)t; return 0; }
int sceGxmSyncObjectCreate(SceGxmSyncObject **s) { *s = (SceGxmSyncObject *)&g_dummy; return 0; }
volatile unsigned int *sceGxmGetNotificationRegion(void) { return g_notifications; }
int sceGxmNotificationWait(const SceGxmNotification *n) {
    if (*n->address != n->value) gpu_problem("waits for the chip, but nothing was sent to it that it could finish");
    return 0;
}
void sceGxmFinish(SceGxmContext *c) { (void)c; }

// A colour surface in our own words: what vitaGL asks back is its format and its data
int sceGxmColorSurfaceInit(SceGxmColorSurface *s, SceGxmColorFormat format, SceGxmColorSurfaceType type, SceGxmColorSurfaceScaleMode scale,
                           SceGxmOutputRegisterSize reg, unsigned int w, unsigned int h, unsigned int stride, void *data) {
    (void)type; (void)scale; (void)reg;
    unsigned *e = s->pbeEmitWords;
    e[0] = format; e[1] = w; e[2] = h; e[3] = stride; e[4] = (unsigned)(uintptr_t)data;
    return 0;
}
void *sceGxmColorSurfaceGetData(const SceGxmColorSurface *s) { return (void *)(uintptr_t)s->pbeEmitWords[4]; }
SceGxmColorFormat sceGxmColorSurfaceGetFormat(const SceGxmColorSurface *s) { return (SceGxmColorFormat)s->pbeEmitWords[0]; }

int sceGxmBeginScene(SceGxmContext *c, unsigned int flags, const SceGxmRenderTarget *t, const SceGxmValidRegion *valid, SceGxmSyncObject *vsync,
                     SceGxmSyncObject *fsync, const SceGxmColorSurface *color, const SceGxmDepthStencilSurface *depth) {
    (void)c; (void)flags; (void)t; (void)valid; (void)vsync; (void)fsync; (void)depth;
    if (g_in_scene) gpu_problem("a scene begins inside another one");
    g_in_scene = true;
    const unsigned *e = color->pbeEmitWords;
    g_s.width = (int)e[1]; g_s.height = (int)e[2]; g_s.stride = (int)e[3];
    g_s.target = (uint8_t *)(uintptr_t)e[4];
    g_s.clip[0] = g_s.clip[1] = 0; g_s.clip[2] = g_s.width - 1; g_s.clip[3] = g_s.height - 1;
    if (gpu_memory_ok(g_s.target, (size_t)(g_s.stride * g_s.height * 4))) gpu_problem("the picture to draw into isn't whole: %dx%d at %p", g_s.width, g_s.height, (void *)g_s.target);
    return 0;
}
int sceGxmEndScene(SceGxmContext *c, const SceGxmNotification *v, const SceGxmNotification *f) {
    (void)c;
    if (!g_in_scene) gpu_problem("a scene ends that never began");
    g_in_scene = false;
    if (v) *v->address = v->value;
    if (f) *f->address = f->value;
    return 0;
}

// The console's chip is behind: while a frame is put together it still draws the two before it. So what a drawing reads (corners, their numbers) has to stay
// as it is until then. Here everything is drawn at once, so that is looked at once more when two more frames have come: is it still the same, and is it still there?
enum { BEHIND = 2, MOST_DRAWS = 4096 };
typedef struct { const uint8_t *numbers; const uint8_t *corners[4]; uint32_t size[4], sum[4], numbers_size, numbers_sum; int streams; } Drawn;
static struct { Drawn draw[MOST_DRAWS]; int n; } g_drawn[BEHIND + 1];
static uint32_t sum_of(const uint8_t *p, uint32_t n) {
    uint32_t sum = n;
    for (; n >= 4; n -= 4, p += 4) { uint32_t w; memcpy(&w, p, 4); sum = (sum ^ w) * 16777619u; }
    return sum;
}
static void check_behind(void) {
    static unsigned frame;
    for (int back = 1; back <= BEHIND; back++) {
        const int k = (int)((frame + BEHIND + 1 - (unsigned)back) % (BEHIND + 1));
        for (int i = 0; i < g_drawn[k].n; i++) {
            Drawn *d = &g_drawn[k].draw[i];
            if (!d->numbers) continue;           // (told already)
            const bool gone = gpu_memory_ok(d->numbers, d->numbers_size) != 0;
            if (gone || sum_of(d->numbers, d->numbers_size) != d->numbers_sum) {
                gpu_problem("the vertex numbers of a drawing %s before the chip was done with it: drawing %d of %d, %d frames later", gone ? "were given back" : "were written over", i, g_drawn[k].n, back);
                d->numbers = NULL;
                continue;
            }
            for (int a = 0; a < d->streams; a++) {
                const bool no = gpu_memory_ok(d->corners[a], d->size[a]) != 0;
                if (!no && sum_of(d->corners[a], d->size[a]) == d->sum[a]) continue;
                gpu_problem("the vertices of a drawing %s before the chip was done with it: drawing %d of %d (%u bytes), %d frames later", no ? "were given back" : "were written over",
                            i, g_drawn[k].n, d->size[a], back);
                d->numbers = NULL;
                break;
            }
        }
    }
    g_drawn[++frame % (BEHIND + 1)].n = 0;
    g_behind = frame % (BEHIND + 1);
}
static void remember(const void *numbers, uint32_t size, const VertexProgram *v, unsigned least, unsigned most) {
    if (g_drawn[g_behind].n == MOST_DRAWS) return;
    Drawn *d = &g_drawn[g_behind].draw[g_drawn[g_behind].n++];
    *d = (Drawn){ .numbers = numbers, .numbers_size = size, .numbers_sum = sum_of(numbers, size), .streams = v->nstreams < 4 ? v->nstreams : 4 };
    for (int i = 0; i < d->streams; i++) {
        const uint32_t step = v->streams[i].stride;
        d->corners[i] = (const uint8_t *)g_s.stream[i] + least * step;
        d->size[i] = step ? (most - least + 1) * step : 16;
        d->sum[i] = sum_of(d->corners[i], d->size[i]);
    }
}
int sceGxmDisplayQueueAddEntry(SceGxmSyncObject *before, SceGxmSyncObject *now, const void *data) {
    (void)before; (void)now;
    char copy[64];
    memcpy(copy, data, g_show_size < sizeof copy ? g_show_size : sizeof copy);
    g_gpu.frames++;
    if (g_later) check_behind();
    g_show(copy);
    return 0;
}

// ---- shaders: their parameters -----------------------------------------------------------------------------------------
#define P(x) ((const Param *)(x))
const SceGxmProgramParameter *sceGxmProgramFindParameterByName(const SceGxmProgram *program, const char *name) {
    const Program *p = (const Program *)program;
    const Param *q = params_of(p);
    for (unsigned i = 0; i < p->nparams; i++) if (!strcmp(param_name(&q[i]), name)) return (const SceGxmProgramParameter *)&q[i];
    return NULL;
}
unsigned int sceGxmProgramGetParameterCount(const SceGxmProgram *p) { return ((const Program *)p)->nparams; }
unsigned int sceGxmProgramGetDefaultUniformBufferSize(const SceGxmProgram *program) {
    const Program *p = (const Program *)program;
    const Param *q = params_of(p);
    unsigned most = 0;
    for (unsigned i = 0; i < p->nparams; i++) {
        if (q[i].category != SCE_GXM_PARAMETER_CATEGORY_UNIFORM || q[i].container != 14) continue;
        unsigned end = (unsigned)q[i].resource + (q[i].array_size > 1 ? 4 * q[i].array_size : q[i].components);
        if (end > most) most = end;
    }
    return most * 4;
}
SceGxmParameterCategory sceGxmProgramParameterGetCategory(const SceGxmProgramParameter *p) { return (SceGxmParameterCategory)P(p)->category; }
SceGxmParameterType sceGxmProgramParameterGetType(const SceGxmProgramParameter *p) { return (SceGxmParameterType)P(p)->type; }
unsigned int sceGxmProgramParameterGetComponentCount(const SceGxmProgramParameter *p) { return P(p)->components; }
unsigned int sceGxmProgramParameterGetContainerIndex(const SceGxmProgramParameter *p) { return P(p)->container; }
unsigned int sceGxmProgramParameterGetArraySize(const SceGxmProgramParameter *p) { return P(p)->array_size; }
unsigned int sceGxmProgramParameterGetResourceIndex(const SceGxmProgramParameter *p) { return (unsigned)P(p)->resource; }
const char *sceGxmProgramParameterGetName(const SceGxmProgramParameter *p) { return param_name(P(p)); }
unsigned int sceGxmProgramParameterGetIndex(const SceGxmProgram *program, const SceGxmProgramParameter *p) { return (unsigned)(P(p) - params_of((const Program *)program)); }
SceBool sceGxmProgramParameterIsSamplerCube(const SceGxmProgramParameter *p) { (void)p; return 0; }

// ---- shaders: made ready for drawing ("patched" with the vertex layout, the blending) --------------------------------------
int sceGxmShaderPatcherCreate(const SceGxmShaderPatcherParams *p, SceGxmShaderPatcher **out) { (void)p; *out = (SceGxmShaderPatcher *)&g_dummy; return 0; }
int sceGxmShaderPatcherRegisterProgram(SceGxmShaderPatcher *sp, const SceGxmProgram *program, SceGxmShaderPatcherId *id) {
    (void)sp;
    if (!program || memcmp(program, "GXP", 4)) { gpu_problem("this is no compiled shader: %p", (const void *)program); return -1; }
    Registered *r = calloc(1, sizeof *r);
    r->program = (const Program *)program;
    *id = (SceGxmShaderPatcherId)r;
    return 0;
}
int sceGxmShaderPatcherForceUnregisterProgram(SceGxmShaderPatcher *sp, SceGxmShaderPatcherId id) { (void)sp; ((Registered *)id)->gone = true; return 0; }

static int format_size(int f) {
    static const uint8_t size[] = { 1, 1, 2, 2, 1, 1, 2, 2, 2, 4, 4 };
    return f < (int)sizeof size ? size[f] : 4;
}
// The console makes a program for every new layout and keeps it, in 1 MB for all of them: a few dozen are normal
enum { LAYOUTS = 4096, MANY = 500 };
static void count_layout(const VertexProgram *v) {
    static uint32_t seen[LAYOUTS];
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof *v; i++) h = (h ^ ((const uint8_t *)v)[i]) * 16777619u;
    for (uint32_t i = h % LAYOUTS, n = 0; n < LAYOUTS; n++, i = (i + 1) % LAYOUTS) {
        if (seen[i] == h) return;
        if (seen[i]) continue;
        seen[i] = h;
        if (++g_gpu.layouts == MANY) gpu_problem("%d different vertex layouts: the console's memory for them runs out", MANY);
        return;
    }
}
int sceGxmShaderPatcherCreateVertexProgram(SceGxmShaderPatcher *sp, SceGxmShaderPatcherId id, const SceGxmVertexAttribute *a, unsigned int na,
                                           const SceGxmVertexStream *st, unsigned int ns, SceGxmVertexProgram **out) {
    (void)sp;
    Registered *r = (Registered *)id;
    if (!r || r->gone) { gpu_problem("a vertex program from a shader that is gone"); return -1; }
    VertexProgram *v = calloc(1, sizeof *v);
    v->r = r;
    v->nattributes = (int)na;
    v->nstreams = (int)ns;
    if (na) memcpy(v->attributes, a, na * sizeof *a);
    if (ns) memcpy(v->streams, st, ns * sizeof *st);
    // Every input of the shader needs a stream; every stream needs a layout the chip can read
    const Param *q = params_of(r->program);
    for (unsigned i = 0; i < r->program->nparams; i++) {
        if (q[i].category != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE) continue;
        bool fed = false;
        for (unsigned k = 0; k < na; k++) fed |= a[k].regIndex == q[i].resource;
        if (!fed) gpu_problem("the shader's input %s gets no data", param_name(&q[i]));
    }
    for (unsigned k = 0; k < na; k++) {
        if (a[k].streamIndex >= ns) { gpu_problem("input %u reads stream %u of %u", k, a[k].streamIndex, ns); continue; }
        int size = format_size(a[k].format);
        if (st[a[k].streamIndex].stride % size || a[k].offset % size) gpu_problem("input %u isn't aligned: offset %u, stride %u, numbers of %d bytes", k, a[k].offset, st[a[k].streamIndex].stride, size);
        if (st[a[k].streamIndex].stride > 2047) gpu_problem("stride %u is more than the chip can do", st[a[k].streamIndex].stride);
    }
    count_layout(v);
    g_gpu.programs++;
    *out = (SceGxmVertexProgram *)v;
    return 0;
}
int sceGxmShaderPatcherCreateFragmentProgram(SceGxmShaderPatcher *sp, SceGxmShaderPatcherId id, SceGxmOutputRegisterFormat format, SceGxmMultisampleMode ms,
                                             const SceGxmBlendInfo *blend, const SceGxmProgram *vertex, SceGxmFragmentProgram **out) {
    (void)sp; (void)format; (void)ms;
    Registered *r = (Registered *)id;
    if (!r || r->gone) { gpu_problem("a fragment program from a shader that is gone"); return -1; }
    FragmentProgram *f = calloc(1, sizeof *f);
    f->r = r;
    f->blends = blend != NULL;
    if (blend) f->blend = *blend;
    const Program *fp = r->program, *vp = (const Program *)vertex;
    if (vp && is_ours(fp) && is_ours(vp)) {
        if (fp->place >= 0 && !vp->out[fp->place]) gpu_problem("the fragment shader reads TEXCOORD%d, the vertex shader doesn't write it", fp->place);
        if (fp->colour >= 0 && !vp->out[fp->colour]) gpu_problem("the fragment shader reads its colour from TEXCOORD%d, the vertex shader doesn't write it", fp->colour);
    }
    g_gpu.programs++;
    *out = (SceGxmFragmentProgram *)f;
    return 0;
}
int sceGxmShaderPatcherCreateMaskUpdateFragmentProgram(SceGxmShaderPatcher *sp, SceGxmFragmentProgram **out) {
    (void)sp;
    FragmentProgram *f = calloc(1, sizeof *f);
    f->mask_only = true;
    *out = (SceGxmFragmentProgram *)f;
    return 0;
}
int sceGxmShaderPatcherReleaseFragmentProgram(SceGxmShaderPatcher *sp, SceGxmFragmentProgram *f) { (void)sp; (void)f; return 0; }

// ---- what is set for the next draw ---------------------------------------------------------------------------------------
void sceGxmSetVertexProgram(SceGxmContext *c, const SceGxmVertexProgram *p) { (void)c; g_s.vertex = (const VertexProgram *)p; }
void sceGxmSetFragmentProgram(SceGxmContext *c, const SceGxmFragmentProgram *p) { (void)c; g_s.fragment = (const FragmentProgram *)p; }
int sceGxmSetVertexStream(SceGxmContext *c, unsigned int i, const void *data) { (void)c; g_s.stream[i] = data; return 0; }
int sceGxmSetFragmentTexture(SceGxmContext *c, unsigned int i, const SceGxmTexture *t) { (void)c; g_s.texture[i] = *t; g_s.texture_set[i] = true; return 0; }
int sceGxmSetVertexTexture(SceGxmContext *c, unsigned int i, const SceGxmTexture *t) { (void)c; (void)i; (void)t; return 0; }
int sceGxmSetVertexUniformBuffer(SceGxmContext *c, unsigned int i, const void *data) { (void)c; (void)i; (void)data; return 0; }
int sceGxmSetFragmentUniformBuffer(SceGxmContext *c, unsigned int i, const void *data) { (void)c; (void)i; (void)data; return 0; }
int sceGxmSetVertexDefaultUniformBuffer(SceGxmContext *c, const void *data) { (void)c; g_s.vertex_uniforms = data; return 0; }
int sceGxmSetFragmentDefaultUniformBuffer(SceGxmContext *c, const void *data) { (void)c; g_s.fragment_uniforms = data; return 0; }

static float g_ring[2][16384];
static unsigned g_ring_at[2];
static void *reserve(int which, const Registered *r) {
    unsigned n = r ? sceGxmProgramGetDefaultUniformBufferSize((const SceGxmProgram *)r->program) / 4 + 4 : 64;
    if (g_ring_at[which] + n > 16384) g_ring_at[which] = 0;
    void *p = &g_ring[which][g_ring_at[which]];
    g_ring_at[which] += n;
    return p;
}
int sceGxmReserveVertexDefaultUniformBuffer(SceGxmContext *c, void **out) { (void)c; *out = reserve(0, g_s.vertex->r); g_s.vertex_uniforms = *out; return 0; }
int sceGxmReserveFragmentDefaultUniformBuffer(SceGxmContext *c, void **out) { (void)c; *out = reserve(1, g_s.fragment->r); g_s.fragment_uniforms = *out; return 0; }
int sceGxmSetUniformDataF(void *buffer, const SceGxmProgramParameter *p, unsigned int offset, unsigned int n, const float *data) {
    memcpy((float *)buffer + P(p)->resource + offset, data, n * sizeof *data);
    return 0;
}
void sceGxmSetViewport(SceGxmContext *c, float x0, float xs, float y0, float ys, float z0, float zs) {
    (void)c; (void)z0; (void)zs;
    g_s.x0 = x0; g_s.xs = xs; g_s.y0 = y0; g_s.ys = ys;
}
void sceGxmSetRegionClip(SceGxmContext *c, SceGxmRegionClipMode mode, unsigned int l, unsigned int t, unsigned int r, unsigned int b) {
    (void)c; (void)mode;
    g_s.clip[0] = (int)l; g_s.clip[1] = (int)t; g_s.clip[2] = (int)r; g_s.clip[3] = (int)b;
}
void sceGxmSetCullMode(SceGxmContext *c, SceGxmCullMode m) { (void)c; g_s.cull = m; }

// Set, but without a meaning for what the game draws (it uses no depth or stencil test)
#define IGNORED1(name, T) void name(SceGxmContext *c, T a) { (void)c; (void)a; }
#define IGNORED2(name, T, U) void name(SceGxmContext *c, T a, U b) { (void)c; (void)a; (void)b; }
#define STENCIL(name) void name(SceGxmContext *c, SceGxmStencilFunc f, SceGxmStencilOp x, SceGxmStencilOp y, SceGxmStencilOp z, unsigned char m, unsigned char w) \
    { (void)c; (void)f; (void)x; (void)y; (void)z; (void)m; (void)w; }
IGNORED1(sceGxmSetFrontDepthFunc, SceGxmDepthFunc) IGNORED1(sceGxmSetBackDepthFunc, SceGxmDepthFunc)
IGNORED1(sceGxmSetFrontDepthWriteEnable, SceGxmDepthWriteMode) IGNORED1(sceGxmSetBackDepthWriteEnable, SceGxmDepthWriteMode)
IGNORED1(sceGxmSetFrontFragmentProgramEnable, SceGxmFragmentProgramMode) IGNORED1(sceGxmSetBackFragmentProgramEnable, SceGxmFragmentProgramMode)
IGNORED1(sceGxmSetFrontPointLineWidth, unsigned int) IGNORED1(sceGxmSetBackPointLineWidth, unsigned int)
IGNORED1(sceGxmSetFrontPolygonMode, SceGxmPolygonMode) IGNORED1(sceGxmSetBackPolygonMode, SceGxmPolygonMode)
IGNORED1(sceGxmSetFrontStencilRef, unsigned int) IGNORED1(sceGxmSetBackStencilRef, unsigned int)
IGNORED1(sceGxmSetFrontVisibilityTestEnable, SceGxmVisibilityTestMode) IGNORED1(sceGxmSetBackVisibilityTestEnable, SceGxmVisibilityTestMode)
IGNORED1(sceGxmSetFrontVisibilityTestIndex, unsigned int) IGNORED1(sceGxmSetBackVisibilityTestIndex, unsigned int)
IGNORED1(sceGxmSetFrontVisibilityTestOp, SceGxmVisibilityTestOp) IGNORED1(sceGxmSetBackVisibilityTestOp, SceGxmVisibilityTestOp)
IGNORED1(sceGxmSetTwoSidedEnable, SceGxmTwoSidedMode)
IGNORED1(sceGxmSetPrecomputedVertexState, const SceGxmPrecomputedVertexState *)
IGNORED2(sceGxmSetFrontDepthBias, int, int) IGNORED2(sceGxmSetBackDepthBias, int, int)
STENCIL(sceGxmSetFrontStencilFunc) STENCIL(sceGxmSetBackStencilFunc)
int sceGxmSetVisibilityBuffer(SceGxmContext *c, void *base, unsigned int stride) { (void)c; (void)base; (void)stride; return 0; }
int sceGxmPushUserMarker(SceGxmContext *c, const char *tag) { (void)c; (void)tag; return 0; }
int sceGxmPopUserMarker(SceGxmContext *c) { (void)c; return 0; }

// ---- textures ---------------------------------------------------------------------------------------------------------------
static int init_texture(SceGxmTexture *t, const void *data, SceGxmTextureFormat f, unsigned w, unsigned h, unsigned mips, unsigned type) {
    uint32_t *c = (uint32_t *)t;
    c[0] = ((mips - 1) & 15) << 17 | 0x3e00090 | ((uint32_t)f & 0x80000000);
    c[1] = (h - 1) | type | (w - 1) << 12 | ((uint32_t)f & 0x1f000000);
    c[2] = (uint32_t)(uintptr_t)data & ~3u;
    c[3] = ((uint32_t)f & 0x7000) << 16 | 0x80000000;
    return 0;
}
int sceGxmTextureInitLinear(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int m) { return init_texture(t, d, f, w, h, m, SCE_GXM_TEXTURE_LINEAR); }
int sceGxmTextureInitSwizzled(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int m) { return init_texture(t, d, f, w, h, m, SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY); }
int sceGxmTextureInitTiled(SceGxmTexture *t, const void *d, SceGxmTextureFormat f, unsigned int w, unsigned int h, unsigned int m) { return init_texture(t, d, f, w, h, m, SCE_GXM_TEXTURE_TILED); }
int sceGxmTextureSetData(SceGxmTexture *t, const void *data) { ((uint32_t *)t)[2] = (uint32_t)(uintptr_t)data & ~3u; return 0; }
int sceGxmTextureSetWidth(SceGxmTexture *t, unsigned int w) { t->generic2.width = w - 1; return 0; }
int sceGxmTextureSetHeight(SceGxmTexture *t, unsigned int h) { t->generic2.height = h - 1; return 0; }

static int transfer_size(SceGxmTransferFormat f) {
    switch ((unsigned)f) {
    case SCE_GXM_TRANSFER_FORMAT_U8_R: return 1;
    case SCE_GXM_TRANSFER_FORMAT_U8U8U8_BGR: return 3;
    case SCE_GXM_TRANSFER_FORMAT_U8U8U8U8_ABGR: case SCE_GXM_TRANSFER_FORMAT_U2U10U10U10_ABGR: case SCE_GXM_TRANSFER_FORMAT_RAW32: return 4;
    case SCE_GXM_TRANSFER_FORMAT_RAW64: return 8;
    case SCE_GXM_TRANSFER_FORMAT_RAW128: return 16;
    default: return 2;
    }
}
int sceGxmTransferCopy(uint32_t w, uint32_t h, uint32_t key, uint32_t mask, SceGxmTransferColorKeyMode km, SceGxmTransferFormat sf, SceGxmTransferType st,
                       const void *src, uint32_t sx, uint32_t sy, int32_t ss, SceGxmTransferFormat df, SceGxmTransferType dt, void *dst, uint32_t dx,
                       uint32_t dy, int32_t ds, SceGxmSyncObject *so, uint32_t flags, const SceGxmNotification *n) {
    (void)key; (void)mask; (void)km; (void)so; (void)flags;
    int size = transfer_size(sf);
    if (st != SCE_GXM_TRANSFER_LINEAR || dt != SCE_GXM_TRANSFER_LINEAR || size != transfer_size(df)) { gpu_problem("a copy of a kind the bench doesn't know"); return -1; }
    for (uint32_t y = 0; y < h; y++)
        memcpy((char *)dst + (int)(dy + y) * ds + dx * (unsigned)size, (const char *)src + (int)(sy + y) * ss + sx * (unsigned)size, w * (unsigned)size);
    if (n) *n->address = n->value;
    return 0;
}
int sceGxmTransferDownscale(SceGxmTransferFormat sf, const void *src, unsigned int sx, unsigned int sy, unsigned int sw, unsigned int sh, int ss,
                            SceGxmTransferFormat df, void *dst, unsigned int dx, unsigned int dy, int ds, SceGxmSyncObject *so, unsigned int flags,
                            const SceGxmNotification *n) {
    (void)sf; (void)src; (void)sx; (void)sy; (void)sw; (void)sh; (void)ss; (void)df; (void)dst; (void)dx; (void)dy; (void)ds; (void)so; (void)flags;
    gpu_problem("the game makes smaller copies of a texture (mipmaps): the bench doesn't");
    if (n) *n->address = n->value;
    return 0;
}
int sceGxmTransferFinish(void) { return 0; }

// ---- drawing ----------------------------------------------------------------------------------------------------------------
static int bytes_per_pixel(uint32_t format) {
    switch (format & 0x9f000000) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8: case SCE_GXM_TEXTURE_BASE_FORMAT_S8: case SCE_GXM_TEXTURE_BASE_FORMAT_P8: return 1;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4: case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5: case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5: case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8: return 2;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8: return 3;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8: return 4;
    default: return 0;
    }
}

static void check_texture(int i) {
    if (i < 0) return;
    if (!g_s.texture_set[i]) { gpu_problem("draws with a texture that was never set (number %d)", i); return; }
    const SceGxmTexture *t = &g_s.texture[i];
    uint32_t w = t->generic2.width + 1, h = t->generic2.height + 1, format = (uint32_t)t->generic2.base_format << 24 | (uint32_t)t->generic.format0 << 31;
    const void *data = (const void *)(uintptr_t)(t->data_addr << 2);
    if (format == SCE_GXM_TEXTURE_BASE_FORMAT_UBC3 && t->generic2.type == 5) { // (DXT5 blocks in the chip's own order)
        if (w != h || w & (w - 1)) gpu_problem("squeezed, but %ux%u: the bench knows only squares", (unsigned)w, (unsigned)h);
        if (gpu_memory_ok(data, w * h)) gpu_problem("a squeezed texture of %ux%u points into memory that isn't its own: %p", (unsigned)w, (unsigned)h, data);
        return;
    }
    int size = bytes_per_pixel(format);
    if (t->generic2.type != 3 || !size) { gpu_problem("a texture of a kind the bench doesn't know: type %u, format %#x", t->generic2.type, (unsigned)format); return; }
    if (gpu_memory_ok(data, ((w + 7) & ~7u) * h * (unsigned)size)) gpu_problem("a texture of %ux%u points into memory that isn't its own: %p", (unsigned)w, (unsigned)h, data);
    if (w > 4096 || h > 4096) gpu_problem("a texture of %ux%u is more than the chip can do", (unsigned)w, (unsigned)h);
}

int sceGxmDraw(SceGxmContext *c, SceGxmPrimitiveType type, SceGxmIndexFormat format, const void *indices, unsigned int n) {
    (void)c;
    const VertexProgram *v = g_s.vertex;
    const FragmentProgram *f = g_s.fragment;
    bool index32 = format == SCE_GXM_INDEX_FORMAT_U32;
    if (!g_in_scene) { gpu_problem("draws outside a scene"); return -1; }
    if (!v || !f) { gpu_problem("draws without a program"); return -1; }
    if (f->mask_only || !is_ours(v->r->program)) return 0;               // vitaGL's own: the scissor's mask
    if (gpu_memory_ok(indices, n * (index32 ? 4 : 2))) { gpu_problem("the vertex numbers are not in the chip's memory: %u at %p", n, indices); return -1; }
    unsigned most = 0, least = ~0u;
    for (unsigned i = 0; i < n; i++) {
        unsigned k = index32 ? ((const uint32_t *)indices)[i] : ((const uint16_t *)indices)[i];
        if (k > most) most = k;
        if (k < least) least = k;
    }
    bool whole = true;
    for (int i = 0; i < v->nattributes; i++) {
        const SceGxmVertexAttribute *a = &v->attributes[i];
        const SceGxmVertexStream *s = &v->streams[a->streamIndex];
        size_t end = (size_t)most * s->stride + a->offset + (size_t)(format_size(a->format) * a->componentCount);
        int bad = gpu_memory_ok(g_s.stream[a->streamIndex], end);
        if (!bad) continue;
        whole = false;
        gpu_problem("%s vertices: input %d of %u, stride %u, up to vertex %u, at %p", bad == 1 ? "reads past the end of its" : "not in the chip's memory: the", i,
                    (unsigned)v->nattributes, s->stride, most, g_s.stream[a->streamIndex]);
    }
    if (!g_s.vertex_uniforms) gpu_problem("draws without the shader's numbers (vertex)");
    const Program *fp = f->r->program;
    if ((fp->uniform >= 0 || fp->alpha_test >= 0) && !g_s.fragment_uniforms) gpu_problem("draws without the shader's numbers (fragment)");
    check_texture(fp->texture);
    check_texture(fp->texture2);
    g_gpu.draws++;
    g_gpu.vertices += n;
    if (g_later && whole && n) remember(indices, n * (index32 ? 4 : 2), v, least, most);
    if (g_gpu_drawing && whole) gpu_draw(&g_s, type, indices, index32, n);
    return 0;
}
int sceGxmDrawInstanced(SceGxmContext *c, SceGxmPrimitiveType type, SceGxmIndexFormat format, const void *indices, unsigned int n, unsigned int wrap) {
    (void)c; (void)type; (void)format; (void)indices; (void)n; (void)wrap;
    gpu_problem("an instanced draw: the bench doesn't know it");
    return -1;
}

// vitaGL prepares its own full-screen draws once: that is how it clears the screen
unsigned int sceGxmGetPrecomputedDrawSize(const SceGxmVertexProgram *v) { (void)v; return 64; }
unsigned int sceGxmGetPrecomputedVertexStateSize(const SceGxmVertexProgram *v) { (void)v; return 64; }
int sceGxmPrecomputedVertexStateInit(SceGxmPrecomputedVertexState *s, const SceGxmVertexProgram *v, void *mem) { (void)s; (void)v; (void)mem; return 0; }
void sceGxmPrecomputedVertexStateSetDefaultUniformBuffer(SceGxmPrecomputedVertexState *s, void *buffer) { (void)s; (void)buffer; }
int sceGxmPrecomputedDrawInit(SceGxmPrecomputedDraw *d, const SceGxmVertexProgram *v, void *mem) { (void)d; (void)v; (void)mem; return 0; }
void sceGxmPrecomputedDrawSetParams(SceGxmPrecomputedDraw *d, SceGxmPrimitiveType type, SceGxmIndexFormat format, const void *indices, unsigned int n) { (void)d; (void)type; (void)format; (void)indices; (void)n; }
int sceGxmDrawPrecomputed(SceGxmContext *c, const SceGxmPrecomputedDraw *d) {
    (void)c; (void)d;
    if (!g_in_scene) gpu_problem("clears outside a scene");
    if (g_s.fragment->mask_only) return 0;
    const SceGxmProgramParameter *p = sceGxmProgramFindParameterByName((const SceGxmProgram *)g_s.fragment->r->program, "u_clear_color");
    if (!p) return 0;
    g_gpu.clears++;
    if (g_gpu_drawing) gpu_fill(&g_s, g_s.fragment_uniforms + P(p)->resource);
    return 0;
}
