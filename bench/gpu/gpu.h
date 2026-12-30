// The real vitaGL on the PC bench: what the parts share (system.c tells what they are).
#pragma once
#include <psp2/gxm.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

// ---- system.c
void gpu_problem(const char *format, ...) __attribute__((format(printf, 1, 2)));
extern unsigned g_gpu_problems;
int gpu_memory_ok(const void *ptr, size_t n);           // 0 yes, 1 past the end of its block, 2 not the chip's memory

// ---- the header of a compiled shader, as far as vitaGL and we read it (the layout is the console's)
typedef struct {
    int32_t name;                 // from the start of this parameter
    uint16_t category : 4, type : 4, components : 4, container : 4;
    uint16_t semantic;
    uint32_t array_size;
    int32_t resource;
} Param;
typedef struct {
    char magic[4];                // "GXP"
    uint32_t version, size, unknown[6];
    uint32_t nparams;             // at 0x24
    uint32_t params;              // from the start of this field
    uint32_t more[5];
    // From here on ours: only in a program made by compiler.c
    char ours[8];                 // "TSTOFAKE", without the 0
    bool vertex, uses_position, matrix_first;
    // a vertex shader: which attribute goes to which texture coordinate (0: none, else 1 + the resource index)
    uint8_t out[10];
    // a fragment shader: what it does, always in the order of the game's shader
    int8_t place, colour;         // the texture coordinate with the place in the texture, with the vertex colour; -1: none
    int8_t texture, texture2;     // the texture's number; -1: none
    bool only_alpha, only_alpha2;
    int16_t full;                 // the uniform that says whether the picture has its colours in full
    int16_t uniform, alpha_test;  // where they are in the uniform buffer, in floats; -1: not used
} Program;
_Static_assert(sizeof(Param) == 16 && offsetof(Program, nparams) == 0x24, "the console's layout");
static inline const Param *params_of(const Program *p) { return (const Param *)((const char *)p + offsetof(Program, params) + p->params); }
static inline const char *param_name(const Param *p) { return (const char *)p + p->name; }
static inline bool is_ours(const Program *p) { return !__builtin_memcmp(p->ours, "TSTOFAKE", 8); }

// ---- gxm.c: what is set when something is drawn
typedef struct { const Program *program; bool gone; } Registered;
typedef struct { Registered *r; int nattributes, nstreams; SceGxmVertexAttribute attributes[16]; SceGxmVertexStream streams[16]; } VertexProgram;
typedef struct { Registered *r; bool blends, mask_only; SceGxmBlendInfo blend; } FragmentProgram;
typedef struct {
    const VertexProgram *vertex;
    const FragmentProgram *fragment;
    const void *stream[16];
    SceGxmTexture texture[16];
    bool texture_set[16];
    const float *vertex_uniforms, *fragment_uniforms;
    float x0, xs, y0, ys;                 // the viewport
    int clip[4];                          // left, top, right, bottom (inside)
    SceGxmCullMode cull;
    uint8_t *target;                      // the picture being drawn, RGBA8
    int width, height, stride;
} DrawState;

// ---- draw.c
extern bool g_gpu_always;                  // every frame is drawn ("always 1")
extern bool g_gpu_drawing;                 // this frame becomes a picture
void gpu_draw(const DrawState *s, SceGxmPrimitiveType type, const void *indices, bool index32, unsigned count);
void gpu_fill(const DrawState *s, const float rgba[4]);
void gpu_take_this_frame(const char *path);
void gpu_frame_shown(const void *base, int w, int h, int stride);
void gpu_want_picture(const char *path);   // of the next whole frame, as a .ppm file

// ---- compiler.c
extern bool g_gpu_fail_shaders;            // every shader comes back empty from now on

// ---- counters, for the bench's report
typedef struct { unsigned long frames, draws, vertices, clears, programs, layouts, compiles, compiles_failed; } GpuStats;
extern GpuStats g_gpu;
