// The real vitaGL on the PC bench, part 4: draws a frame into a picture. Only when one is asked for (gpu_want_picture):
// it takes about a second under qemu. It does what the console's chip does for this game: flat triangles with one or two
// textures, colours, blending, the alpha test and the clip rectangle. Not: depth, stencil, mipmaps, antialiasing.
#include "gpu.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

bool g_gpu_drawing, g_gpu_always;
static char g_path[300];
static FILE *g_list;                     // BENCH_DRAWS=1: what was drawn goes into PICTURE.txt, a line for each draw
static int g_state;                       // 0 nothing asked, 1 wait for the next frame's start, 2 this frame is drawn

void gpu_want_picture(const char *path) { snprintf(g_path, sizeof g_path, "%s", path); g_state = 1; }
// The frame that begins now, for a test that draws it itself. (The other one is for a clock: it waits for the end of the frame that is being drawn)
void gpu_take_this_frame(const char *path) { snprintf(g_path, sizeof g_path, "%s", path); remove(path); g_state = 2; g_gpu_drawing = true; }

void gpu_frame_shown(const void *base, int w, int h, int stride) {
    const bool always = g_gpu_always;            // every frame is drawn, also when no picture of it is wanted: for what reads the screen itself (the city photo)
    if (always && g_state != 2) g_gpu_drawing = true;
    if (g_state == 1) {
        char list[310];
        snprintf(list, sizeof list, "%s.txt", g_path);
        if (getenv("BENCH_DRAWS")) g_list = fopen(list, "w");
        g_state = 2;
        g_gpu_drawing = true;
        return;
    }
    if (g_state != 2) return;
    if (g_list) { fclose(g_list); g_list = NULL; }
    g_state = 0;
    g_gpu_drawing = always;
    FILE *f = fopen(g_path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", w, h);
    for (int y = 0; y < h; y++) {
        const uint8_t *p = (const uint8_t *)base + y * stride * 4;
        uint8_t line[960 * 3];
        for (int x = 0; x < w && x < 960; x++) memcpy(&line[x * 3], &p[x * 4], 3);
        fwrite(line, 3, (size_t)w, f);
    }
    fclose(f);
    printf("[gpu] picture: %s\n", g_path);
}

static uint8_t to8(float v) { return v <= 0 ? 0 : v >= 1 ? 255 : (uint8_t)(v * 255 + 0.5f); }

void gpu_fill(const DrawState *s, const float c[4]) {
    uint8_t rgba[4] = { to8(c[0]), to8(c[1]), to8(c[2]), to8(c[3]) };
    for (int y = s->clip[1]; y <= s->clip[3] && y < s->height; y++)
        for (int x = s->clip[0]; x <= s->clip[2] && x < s->width; x++) memcpy(s->target + (y * s->stride + x) * 4, rgba, 4);
}

// ---- textures ------------------------------------------------------------------------------------------------------------
typedef struct { const uint8_t *data; int w, h, pitch, size; uint32_t format, swizzle; int umode, vmode; bool linear; } Tex;

static Tex open_texture(const SceGxmTexture *t) {
    Tex x;
    x.w = t->generic2.width + 1;
    x.h = t->generic2.height + 1;
    x.format = (uint32_t)t->generic2.base_format << 24 | (uint32_t)t->generic.format0 << 31;
    x.swizzle = t->swizzle_format;
    x.data = (const uint8_t *)(uintptr_t)(t->data_addr << 2);
    x.size = x.format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8 ? 4 : x.format == SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8 ? 3
           : x.format == SCE_GXM_TEXTURE_BASE_FORMAT_U8 ? 1 : 2;
    x.pitch = ((x.w + 7) & ~7) * x.size;
    x.umode = t->generic.uaddr_mode;
    x.vmode = t->generic.vaddr_mode;
    x.linear = t->generic.mag_filter == SCE_GXM_TEXTURE_FILTER_LINEAR;
    return x;
}

static int wrap(int i, int n, int mode) {
    if (mode == SCE_GXM_TEXTURE_ADDR_REPEAT) { i %= n; return i < 0 ? i + n : i; }
    if (mode == SCE_GXM_TEXTURE_ADDR_MIRROR) { i %= 2 * n; if (i < 0) i += 2 * n; return i < n ? i : 2 * n - 1 - i; }
    return i < 0 ? 0 : i >= n ? n - 1 : i;
}

// One dot of a DXT5 block. The blocks lie so that the bits of y and x take turns, y first
static void squeezed_texel(const uint8_t *data, unsigned x, unsigned y, float c[4]) {
    unsigned at = 0;
    for (int i = 0; i < 12; i++) at |= (y / 4 >> i & 1) << 2 * i | (x / 4 >> i & 1) << (2 * i + 1);
    const uint8_t *b = data + 16 * at;
    const unsigned i = y % 4 * 4 + x % 4;
    uint64_t which = 0;
    for (int k = 0; k < 6; k++) which |= (uint64_t)b[2 + k] << 8 * k;
    const unsigned a = which >> 3 * i & 7, a0 = b[0], a1 = b[1];
    c[3] = (float)(a < 2 ? b[a] : a0 > a1 ? ((8 - a) * a0 + (a - 1) * a1) / 7 : a == 6 ? 0 : a == 7 ? 255 : ((6 - a) * a0 + (a - 1) * a1) / 5) / 255;
    const unsigned e[2] = { b[8] | (unsigned)b[9] << 8, b[10] | (unsigned)b[11] << 8 }, k = b[12 + i / 4] >> i % 4 * 2 & 3;
    float p[2][3];
    for (int s = 0; s < 2; s++) { p[s][0] = (float)(e[s] >> 11) / 31; p[s][1] = (float)(e[s] >> 5 & 63) / 63; p[s][2] = (float)(e[s] & 31) / 31; }
    // As with DXT1: with the first end not greater than the second there are three colours, and the fourth is black. (On paper DXT5 has always four; the Vita's chip showed black dots all over.)
    if (e[0] <= e[1] && k == 3) { c[0] = c[1] = c[2] = 0; return; }
    const float part = k == 0 ? 0 : k == 1 ? 1 : e[0] <= e[1] ? 0.5f : k == 2 ? 1 / 3.0f : 2 / 3.0f;
    for (int s = 0; s < 3; s++) c[s] = p[0][s] * (1 - part) + p[1][s] * part;
}
static void texel(const Tex *t, int x, int y, float c[4]) {
    if (t->format == SCE_GXM_TEXTURE_BASE_FORMAT_UBC3) { squeezed_texel(t->data, (unsigned)wrap(x, t->w, t->umode), (unsigned)wrap(y, t->h, t->vmode), c); return; }
    const uint8_t *p = t->data + wrap(y, t->h, t->vmode) * t->pitch + wrap(x, t->w, t->umode) * t->size;
    unsigned v = t->size == 2 ? p[0] | (unsigned)p[1] << 8 : 0;
    switch (t->format) {
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8U8:                      // ABGR: red is the first byte
        for (int i = 0; i < 4; i++) c[i] = p[i] / 255.0f;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8U8:
        for (int i = 0; i < 3; i++) c[i] = p[i] / 255.0f;
        c[3] = 1;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U4U4U4U4: {                    // GL's 4444 is RGBA with red in the highest bits
        float n[4] = { (float)(v >> 12) / 15, (float)(v >> 8 & 15) / 15, (float)(v >> 4 & 15) / 15, (float)(v & 15) / 15 };
        if (t->swizzle == 2) memcpy(c, n, sizeof n);                 // RGBA
        else { c[0] = n[3]; c[1] = n[2]; c[2] = n[1]; c[3] = n[0]; } // ABGR
        break;
    }
    case SCE_GXM_TEXTURE_BASE_FORMAT_U5U6U5:
        c[0] = (float)(v >> 11) / 31; c[1] = (float)(v >> 5 & 63) / 63; c[2] = (float)(v & 31) / 31; c[3] = 1;
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U1U5U5U5:
        c[0] = (float)(v >> 11) / 31; c[1] = (float)(v >> 6 & 31) / 31; c[2] = (float)(v >> 1 & 31) / 31; c[3] = (float)(v & 1);
        break;
    case SCE_GXM_TEXTURE_BASE_FORMAT_U8U8:                          // GRRR: brightness, then alpha (the fonts)
        c[0] = c[1] = c[2] = p[0] / 255.0f; c[3] = p[1] / 255.0f;
        break;
    default:
        c[0] = c[1] = c[2] = p[0] / 255.0f; c[3] = 1;
        break;
    }
}

static void sample(const Tex *t, float u, float v, float c[4]) {
    u *= (float)t->w; v *= (float)t->h;
    if (!t->linear) { texel(t, (int)floorf(u), (int)floorf(v), c); return; }
    u -= 0.5f; v -= 0.5f;
    int x = (int)floorf(u), y = (int)floorf(v);
    float fx = u - (float)x, fy = v - (float)y, q[4][4];
    texel(t, x, y, q[0]); texel(t, x + 1, y, q[1]); texel(t, x, y + 1, q[2]); texel(t, x + 1, y + 1, q[3]);
    for (int i = 0; i < 4; i++) c[i] = (q[0][i] * (1 - fx) + q[1][i] * fx) * (1 - fy) + (q[2][i] * (1 - fx) + q[3][i] * fx) * fy;
}

// ---- vertices ---------------------------------------------------------------------------------------------------------------
typedef struct { float x, y, u, v, c[4]; bool shown; } Vertex;

// One input of a vertex: missing numbers are 0, 0, 0, 1
static void fetch(const DrawState *s, int resource, unsigned index, float out[4]) {
    out[0] = out[1] = out[2] = 0; out[3] = 1;
    for (int i = 0; i < s->vertex->nattributes; i++) {
        const SceGxmVertexAttribute *a = &s->vertex->attributes[i];
        if (a->regIndex != resource) continue;
        const uint8_t *p = (const uint8_t *)s->stream[a->streamIndex] + index * s->vertex->streams[a->streamIndex].stride + a->offset;
        for (int k = 0; k < a->componentCount && k < 4; k++) {
            float f; int16_t h; uint16_t uh;
            switch (a->format) {
            case SCE_GXM_ATTRIBUTE_FORMAT_F32: memcpy(&f, p + 4 * k, 4); out[k] = f; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U8N: out[k] = p[k] / 255.0f; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U8: out[k] = p[k]; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_S16: memcpy(&h, p + 2 * k, 2); out[k] = h; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_S16N: memcpy(&h, p + 2 * k, 2); out[k] = (float)h / 32767; break;
            case SCE_GXM_ATTRIBUTE_FORMAT_U16N: memcpy(&uh, p + 2 * k, 2); out[k] = (float)uh / 65535; break;
            default: gpu_problem("a vertex format the bench doesn't know: %d", a->format); break;
            }
        }
    }
}

static Vertex shade(const DrawState *s, unsigned index) {
    const Program *vp = s->vertex->r->program, *fp = s->fragment->r->program;
    const Param *q = params_of(vp);
    Vertex v = { .c = { 1, 1, 1, 1 } };
    float in[4], clip[4];
    int position = 0;
    for (unsigned i = 0; i < vp->nparams; i++) if (!strcmp(param_name(&q[i]), "position")) position = q[i].resource;
    fetch(s, position, index, in);
    in[3] = 1;
    const float *m = s->vertex_uniforms;                            // matWorldViewProj comes first in the buffer
    for (int i = 0; i < 4; i++) clip[i] = m[i * 4] * in[0] + m[i * 4 + 1] * in[1] + m[i * 4 + 2] * in[2] + m[i * 4 + 3] * in[3];
    if (clip[3] <= 0) return v;
    v.shown = true;
    v.x = s->x0 + s->xs * clip[0] / clip[3];
    v.y = s->y0 + s->ys * clip[1] / clip[3];
    if (fp->place >= 0) { fetch(s, vp->out[fp->place] - 1, index, in); v.u = in[0]; v.v = in[1]; }
    if (fp->colour >= 0) fetch(s, vp->out[fp->colour] - 1, index, v.c);
    return v;
}

// ---- pixels --------------------------------------------------------------------------------------------------------------------
static float factor(int f, int i, const float s[4], const float d[4]) {
    switch (f) {
    case SCE_GXM_BLEND_FACTOR_ZERO: return 0;
    case SCE_GXM_BLEND_FACTOR_SRC_COLOR: return s[i];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR: return 1 - s[i];
    case SCE_GXM_BLEND_FACTOR_SRC_ALPHA: return s[3];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA: return 1 - s[3];
    case SCE_GXM_BLEND_FACTOR_DST_COLOR: return d[i];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR: return 1 - d[i];
    case SCE_GXM_BLEND_FACTOR_DST_ALPHA: return d[3];
    case SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_ALPHA: return 1 - d[3];
    default: return 1;
    }
}
static float blend(int func, float s, float fs, float d, float fd) {
    switch (func) {
    case SCE_GXM_BLEND_FUNC_ADD: return s * fs + d * fd;
    case SCE_GXM_BLEND_FUNC_SUBTRACT: return s * fs - d * fd;
    case SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT: return d * fd - s * fs;
    case SCE_GXM_BLEND_FUNC_MIN: return s < d ? s : d;
    case SCE_GXM_BLEND_FUNC_MAX: return s > d ? s : d;
    default: return s;
    }
}
static float clamp(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

typedef struct { const DrawState *s; const Program *fp; Tex t1, t2; } Job;

static void pixel(const Job *j, int x, int y, float u, float v, const float vc[4]) {
    const DrawState *s = j->s;
    const Program *fp = j->fp;
    float c[4] = { 1, 1, 1, 1 };
    if (fp->texture >= 0) { sample(&j->t1, u, v, c); if (fp->only_alpha) c[0] = c[1] = c[2] = 1; }
    if (fp->full >= 0) { const float f = s->fragment_uniforms[fp->full]; for (int i = 0; i < 3; i++) c[i] *= 1 - f + f * c[3]; }
    if (fp->colour >= 0) for (int i = 0; i < 4; i++) c[i] *= vc[i];
    if (fp->uniform >= 0) for (int i = 0; i < 4; i++) c[i] *= s->fragment_uniforms[fp->uniform + i];
    if (fp->alpha_test >= 0 && c[3] < s->fragment_uniforms[fp->alpha_test]) return;
    if (fp->texture2 >= 0) {
        float b[4];
        sample(&j->t2, u, v, b);
        if (fp->only_alpha2) b[0] = b[1] = b[2] = 1;
        for (int i = 0; i < 4; i++) c[i] += b[i] * 0.30f - 0.15f;
        c[3] *= b[3];
    }
    for (int i = 0; i < 4; i++) c[i] = clamp(c[i]);
    uint8_t *p = s->target + (y * s->stride + x) * 4;
    const FragmentProgram *f = s->fragment;
    if (f->blends) {
        float d[4] = { p[0] / 255.0f, p[1] / 255.0f, p[2] / 255.0f, p[3] / 255.0f }, o[4];
        for (int i = 0; i < 4; i++)
            o[i] = blend(i < 3 ? f->blend.colorFunc : f->blend.alphaFunc, c[i], factor(i < 3 ? f->blend.colorSrc : f->blend.alphaSrc, i, c, d),
                         d[i], factor(i < 3 ? f->blend.colorDst : f->blend.alphaDst, i, c, d));
        static const uint8_t bit[4] = { SCE_GXM_COLOR_MASK_R, SCE_GXM_COLOR_MASK_G, SCE_GXM_COLOR_MASK_B, SCE_GXM_COLOR_MASK_A };
        for (int i = 0; i < 4; i++) if (f->blend.colorMask & bit[i]) p[i] = to8(o[i]);
    } else {
        for (int i = 0; i < 4; i++) p[i] = to8(c[i]);
    }
}

static void triangle(const Job *j, const Vertex *a, const Vertex *b, const Vertex *c) {
    if (!a->shown || !b->shown || !c->shown) return;
    float area = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (area == 0 || area != area) return;
    if (area < 0) { const Vertex *t = b; b = c; c = t; area = -area; }
    const int *clip = j->s->clip;
    int x0 = (int)floorf(fminf(a->x, fminf(b->x, c->x))), x1 = (int)ceilf(fmaxf(a->x, fmaxf(b->x, c->x)));
    int y0 = (int)floorf(fminf(a->y, fminf(b->y, c->y))), y1 = (int)ceilf(fmaxf(a->y, fmaxf(b->y, c->y)));
    if (x0 < clip[0]) x0 = clip[0];
    if (y0 < clip[1]) y0 = clip[1];
    if (x1 > clip[2]) x1 = clip[2];
    if (y1 > clip[3]) y1 = clip[3];
    // On an edge shared by two triangles a pixel belongs to one of them: the top-left rule
    bool eab = b->y < a->y || (b->y == a->y && b->x > a->x), ebc = c->y < b->y || (c->y == b->y && c->x > b->x), eca = a->y < c->y || (a->y == c->y && a->x > c->x);
    for (int y = y0; y <= y1; y++) {
        for (int x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f, py = (float)y + 0.5f;
            float wc = (b->x - a->x) * (py - a->y) - (b->y - a->y) * (px - a->x);
            float wa = (c->x - b->x) * (py - b->y) - (c->y - b->y) * (px - b->x);
            float wb = (a->x - c->x) * (py - c->y) - (a->y - c->y) * (px - c->x);
            if (wa < 0 || wb < 0 || wc < 0 || (wc == 0 && !eab) || (wa == 0 && !ebc) || (wb == 0 && !eca)) continue;
            wa /= area; wb /= area; wc /= area;
            float col[4];
            for (int i = 0; i < 4; i++) col[i] = a->c[i] * wa + b->c[i] * wb + c->c[i] * wc;
            pixel(j, x, y, a->u * wa + b->u * wb + c->u * wc, a->v * wa + b->v * wb + c->v * wc, col);
        }
    }
}

void gpu_draw(const DrawState *s, SceGxmPrimitiveType type, const void *indices, bool index32, unsigned n) {
    Job j = { .s = s, .fp = s->fragment->r->program };
    if (j.fp->texture >= 0) j.t1 = open_texture(&s->texture[j.fp->texture]);
    if (j.fp->texture2 >= 0) j.t2 = open_texture(&s->texture[j.fp->texture2]);
    Vertex v[3];
    float box[8] = { 1e9f, 1e9f, -1e9f, -1e9f, 1e9f, 1e9f, -1e9f, -1e9f }, colour[4] = { 0 };       // on the screen; in the texture
    for (unsigned i = 0; i < n; i++) {
        Vertex now = shade(s, index32 ? ((const uint32_t *)indices)[i] : ((const uint16_t *)indices)[i]);
        const float at[4] = { now.x, now.y, now.u * (float)j.t1.w, now.v * (float)j.t1.h };
        for (int k = 0; k < 4; k++) { float *b = &box[k / 2 * 4 + k % 2]; b[0] = fminf(b[0], at[k]); b[2] = fmaxf(b[2], at[k]); }
        for (int k = 0; k < 4; k++) colour[k] = fmaxf(colour[k], now.c[k]);
        if (type == SCE_GXM_PRIMITIVE_TRIANGLES) {
            v[i % 3] = now;
            if (i % 3 == 2) triangle(&j, &v[0], &v[1], &v[2]);
        } else if (type == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP) {
            if (i >= 2) { if (i & 1) triangle(&j, &v[1], &v[0], &now); else triangle(&j, &v[0], &v[1], &now); v[0] = v[1]; v[1] = now; }
            else v[i] = now;
        } else if (type == SCE_GXM_PRIMITIVE_TRIANGLE_FAN) {
            if (i >= 2) { triangle(&j, &v[0], &v[1], &now); v[1] = now; }
            else v[i] = now;
        } else { gpu_problem("draws lines or points: the bench has none"); return; }
    }
    if (!g_list) return;
    fprintf(g_list, "%u points at %.0f,%.0f to %.0f,%.0f", n, box[0], box[1], box[2], box[3]);
    if (j.fp->texture >= 0) fprintf(g_list, "; texture %dx%d at %p, from %.0f,%.0f to %.0f,%.0f", j.t1.w, j.t1.h, (const void *)j.t1.data, box[4], box[5], box[6], box[7]);
    if (j.fp->colour >= 0) fprintf(g_list, "; colours up to %.2f %.2f %.2f %.2f", colour[0], colour[1], colour[2], colour[3]);
    if (j.fp->uniform >= 0) { const float *u = &s->fragment_uniforms[j.fp->uniform]; fprintf(g_list, "; times %.2f %.2f %.2f %.2f", u[0], u[1], u[2], u[3]); }
    if (n > 60 && box[0] == box[2]) {
        const SceGxmVertexAttribute *a = s->vertex->attributes;
        for (int i = 0; i < s->vertex->nattributes; i++) {
            fprintf(g_list, "\n   attribute %d: stream %d %p +%d, stride %d, format %d x%d:", i, a[i].streamIndex, s->stream[a[i].streamIndex], a[i].offset, s->vertex->streams[a[i].streamIndex].stride, a[i].format, a[i].componentCount);
            const float *f = (const float *)((const char *)s->stream[a[i].streamIndex] + a[i].offset);
            for (int k = 0; k < 24; k++) fprintf(g_list, " %g", f[k]);
        }
        fprintf(g_list, "\n  indices:"); for (int k = 0; k < 24; k++) fprintf(g_list, " %d", ((const uint16_t *)indices)[k]);
    }
    fprintf(g_list, "\n");
}
