// The game's graphics calls through our tables (gl_syms.c, gl_vita.c, shaders.c) into the real vitaGL, on the bench's
// stand-in for the Vita's chip (bench/gpu). Draws small things the way the game does and looks at the pixels; then lets
// the shader compiler fail, which crashed the game at its title in 0.2.4. Runs three times with one data folder: "first" makes
// the shaders and keeps them, "kept" takes them back, "damaged" finds the file spoilt.
#include "../bench/gpu/bench_gl.h"
int bench_width = 960, bench_height = 544, bench_real_width = 960, bench_real_height = 544;
#include "../bench/gpu/gpu.h"
#include "../src/core/log.h"
#include "../src/gfx/batch.h"
#include "../src/gfx/gl_vita.h"
#include "../src/gfx/shaders.h"
#include "../src/loader/symbols.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <vitaGL.h>

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

extern const SymEntry g_gl_syms[];

// The game's side: every function is found by its name and called as Android code does it (floats in integer registers)
#define ANDROID __attribute__((pcs("aapcs")))
#define GL(ret, name, ...) static ret (*name)(__VA_ARGS__) ANDROID
GL(unsigned, CreateShader, unsigned); GL(void, ShaderSource, unsigned, int, const char *const *, const int *); GL(void, CompileShader, unsigned);
GL(void, GetShaderiv, unsigned, unsigned, int *); GL(void, DeleteShader, unsigned); GL(unsigned, CreateProgram, void);
GL(void, AttachShader, unsigned, unsigned); GL(void, BindAttribLocation, unsigned, unsigned, const char *); GL(void, LinkProgram, unsigned);
GL(void, GetProgramiv, unsigned, unsigned, int *); GL(int, GetUniformLocation, unsigned, const char *); GL(void, UseProgram, unsigned);
GL(void, UniformMatrix4fv, int, int, unsigned char, const float *); GL(void, Uniform4fv, int, int, const float *); GL(void, Uniform1f, int, float);
GL(void, Uniform1i, int, int); GL(void, VertexAttribPointer, unsigned, int, unsigned, unsigned char, int, const void *);
GL(void, EnableVertexAttribArray, unsigned); GL(void, DrawElements, unsigned, int, unsigned, const void *); GL(void, ClearColor, float, float, float, float);
GL(void, Clear, unsigned); GL(void, GenTextures, int, unsigned *); GL(void, BindTexture, unsigned, unsigned); GL(void, TexParameterf, unsigned, unsigned, float);
GL(void, TexImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void *); GL(void, GetIntegerv, unsigned, int *);
GL(void, TexSubImage2D, unsigned, int, int, int, int, int, unsigned, unsigned, const void *); GL(void, DisableVertexAttribArray, unsigned);
GL(void, ActiveTexture, unsigned); GL(void, BlendFunc, unsigned, unsigned); GL(void, Enable, unsigned); GL(void, Disable, unsigned); GL(void, GenBuffers, int, unsigned *); GL(void, BindBuffer, unsigned, unsigned); GL(void, BufferData, unsigned, int, const void *, unsigned);

static void find_functions(void) {
#define FIND(name) do { *(void **)&name = sym_lookup("gl" #name); if (!name) { printf("FAIL: the game has no gl" #name "\n"); exit(1); } } while (0)
    FIND(CreateShader); FIND(ShaderSource); FIND(CompileShader); FIND(GetShaderiv); FIND(DeleteShader); FIND(CreateProgram); FIND(AttachShader);
    FIND(BindAttribLocation); FIND(LinkProgram); FIND(GetProgramiv); FIND(GetUniformLocation); FIND(UseProgram); FIND(UniformMatrix4fv);
    FIND(Uniform4fv); FIND(Uniform1f); FIND(Uniform1i); FIND(VertexAttribPointer); FIND(EnableVertexAttribArray); FIND(DrawElements);
    FIND(ClearColor); FIND(Clear); FIND(GenTextures); FIND(BindTexture); FIND(TexParameterf); FIND(TexImage2D); FIND(GetIntegerv);
    FIND(ActiveTexture); FIND(BlendFunc); FIND(Enable); FIND(Disable); FIND(TexSubImage2D); FIND(DisableVertexAttribArray); FIND(GenBuffers); FIND(BindBuffer); FIND(BufferData);
}

// The game's two files are EA's, so they are not here. shaders.c takes an empty text for them too: a file the game
// could not open.
static const char k_vsh[] = "", k_fsh[] = "";

// As the game does it (libscorpio 0x1364fec): two shaders from its #defines and a text, then the program. 0: it failed
static unsigned program(const char *defines, const char *vertex, const char *fragment) {
    unsigned s[2], p = CreateProgram();
    for (int i = 0; i < 2; i++) {
        const char *parts[] = { defines, i ? fragment : vertex };
        int ok = 0;
        s[i] = CreateShader(i ? 0x8B30 : 0x8B31);
        ShaderSource(s[i], 2, parts, NULL);
        CompileShader(s[i]);
        GetShaderiv(s[i], 0x8B81, &ok);
        if (!ok) return 0;
    }
    AttachShader(p, s[0]);
    AttachShader(p, s[1]);
    BindAttribLocation(p, 1, "position");
    BindAttribLocation(p, 2, "uvs");
    BindAttribLocation(p, 3, "colourRGBA");
    LinkProgram(p);
    int ok = 0;
    GetProgramiv(p, 0x8B82, &ok);
    DeleteShader(s[0]);
    DeleteShader(s[1]);
    return ok ? p : 0;
}

typedef struct { float x, y, z, u, v; uint8_t rgba[4]; } Vertex;

// A square from (x, y) to (x + 100, y + 100) in screen pixels
static void square(unsigned p, float x, float y, const uint8_t rgba[4], const float colour[4], float alpha_test) {
    static const float pixels[16] = { 2 / 960.0f, 0, 0, -1, 0, -2 / 544.0f, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1 };      // rows: v * M in the game's GLSL
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 };
    Vertex v[4];
    for (int i = 0; i < 4; i++) {
        v[i] = (Vertex){ x + 100 * (float)(i & 1), y + 100 * (float)(i >> 1), 0, (float)(i & 1), (float)(i >> 1), { 255, 255, 255, 255 } };
        if (rgba) memcpy(v[i].rgba, rgba, 4);
    }
    UseProgram(p);
    UniformMatrix4fv(GetUniformLocation(p, "matWorldViewProj"), 1, 0, pixels);
    if (colour) Uniform4fv(GetUniformLocation(p, "diffuseColour"), 1, colour);
    if (alpha_test >= 0) Uniform1f(GetUniformLocation(p, "gAlphaTestVal"), alpha_test);
    Uniform1i(GetUniformLocation(p, "diffuseTexture"), 0);
    VertexAttribPointer(1, 3, 0x1406, 0, sizeof(Vertex), &v[0].x);
    VertexAttribPointer(2, 2, 0x1406, 0, sizeof(Vertex), &v[0].u);
    VertexAttribPointer(3, 4, 0x1401, 1, sizeof(Vertex), v[0].rgba);
    for (unsigned i = 1; i <= 3; i++) EnableVertexAttribArray(i);
    DrawElements(4, 6, 0x1403, order);
}

static void set_up(unsigned p, const float colour[4]) {
    static const float pixels[16] = { 2 / 960.0f, 0, 0, -1, 0, -2 / 544.0f, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1 };
    UseProgram(p);
    UniformMatrix4fv(GetUniformLocation(p, "matWorldViewProj"), 1, 0, pixels);
    Uniform4fv(GetUniformLocation(p, "diffuseColour"), 1, colour);
    Uniform1i(GetUniformLocation(p, "diffuseTexture"), 0);
}

// An animated building: all its pictures one after the other in a buffer, 5000 squares, each at its own place. Until 0.2.9 what
// lay more than 64 KB into the buffer was drawn from a wrong place: the Kwik-E-Mart wasn't there.
enum { PIECES = 5000 };
static void building(unsigned p, const float colour[4], unsigned buffer, int piece) {
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 };
    set_up(p, colour);
    BindBuffer(0x8892, buffer);
    const char *at = (const char *)0 + (size_t)piece * 4 * 20;
    VertexAttribPointer(1, 3, 0x1406, 0, 20, at);
    VertexAttribPointer(2, 2, 0x1406, 0, 20, at + 12);
    EnableVertexAttribArray(1);
    EnableVertexAttribArray(2);
    DisableVertexAttribArray(3);
    DrawElements(4, 6, 0x1403, order);
    BindBuffer(0x8892, 0);
}
static unsigned building_buffer(void) {
    float *f = malloc(PIECES * 80), *at = f;
    for (int i = 0; i < PIECES; i++)
        for (int k = 0; k < 4; k++, at += 5) {
            at[0] = (float)(i % 9 * 100 + (k & 1) * 90); at[1] = (float)(i / 9 % 5 * 100 + (k >> 1) * 90); at[2] = 0;
            at[3] = (float)(k & 1); at[4] = (float)(k >> 1);
        }
    unsigned b;
    GenBuffers(1, &b);
    BindBuffer(0x8892, b);
    BufferData(0x8892, PIECES * 80, f, 0x88E4);
    BindBuffer(0x8892, 0);
    free(f);
    return b;
}

static uint8_t g_picture[960 * 544 * 3];
static void take_picture(void) {
    char path[300];
    snprintf(path, sizeof path, "%s/picture.ppm", plat_data_dir());
    FILE *f = fopen(path, "rb");
    CHECK(f && fseek(f, 15, SEEK_SET) == 0 && fread(g_picture, 1, sizeof g_picture, f) == sizeof g_picture);    // "P6\n960 544\n255\n"
    if (f) fclose(f);
}
static bool is_colour(int x, int y, int r, int g, int b) {
    const uint8_t *p = &g_picture[(y * 960 + x) * 3];
    bool ok = abs(p[0] - r) <= 2 && abs(p[1] - g) <= 2 && abs(p[2] - b) <= 2;
    if (!ok) printf("at %d,%d: %d %d %d, not %d %d %d\n", x, y, p[0], p[1], p[2], r, g, b);
    return ok;
}

static bool there(const char *path) { FILE *f = fopen(path, "rb"); if (f) fclose(f); return f; }

// A full screen as the town has it: hundreds of pictures from a few pages, one over the other, some outside the screen. Drawn as the game draws them
// they are joined (batch.c); as strips they can't be. Both have to look the same, also when the buffer for what is joined begins from the start again
enum { MANY = 900 };
static int g_break;                              // here a picture for a third place is asked for, which can't be written down
static struct { bool keep; float size, x, y; } g_seen = { false, 1, 0, 0 };         // keep: to be shown again; from where it is looked at
static void many(unsigned p, const unsigned pages[3], unsigned seed, bool joined) {
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 }, strip[4] = { 0, 1, 2, 3 };
    ClearColor(0, 0, 1, 1);
    Clear(0x4100);
    UseProgram(p);
    Uniform1i(GetUniformLocation(p, "diffuseTexture"), 0);
    BlendFunc(1, 0x0303);
    Enable(0x0BE2);
    for (unsigned i = 1; i <= 2; i++) EnableVertexAttribArray(i);
    DisableVertexAttribArray(3);
    if (g_seen.keep) batch_keep(true);
#define RANDOM(n) ((float)((seed = seed * 1103515245u + 12345u) >> 16 & 0x7fff) * (n) / 32768)
    for (int i = 0; i < MANY; i++) {
        const float x = RANDOM(1200) - 120, y = RANDOM(700) - 80, w = 8 + RANDOM(60), h = 8 + RANDOM(60), way = RANDOM(1) < 0.5f ? -1 : 1;
        const float s = g_seen.size, place[16] = { s * way * 2 * w / 960, 0, 0, s * (x / 480 - 1) + g_seen.x, 0, s * -2 * h / 544, 0, s * (1 - y / 272) + g_seen.y, 0, 0, 1, 0, 0, 0, 0, 1 };
        const float colour[4] = { 1, RANDOM(1) < 0.1f ? 0.5f : 1, 1, 1 };
        if (g_break && i == g_break) { ActiveTexture(0x84C2); BindTexture(0x0DE1, pages[0]); ActiveTexture(0x84C0); }
        Vertex v[4];
        for (int k = 0; k < 4; k++) v[k] = (Vertex){ (float)(k & 1), (float)(k >> 1), 0, (float)(k & 1), (float)(k >> 1), { 255, 255, 255, 255 } };
        BindTexture(0x0DE1, pages[(int)RANDOM(3)]);
        UniformMatrix4fv(GetUniformLocation(p, "matWorldViewProj"), 1, 0, place);
        Uniform4fv(GetUniformLocation(p, "diffuseColour"), 1, colour);
        VertexAttribPointer(1, 3, 0x1406, 0, sizeof(Vertex), &v[0].x);
        VertexAttribPointer(2, 2, 0x1406, 0, sizeof(Vertex), &v[0].u);
        if (joined) DrawElements(4, 6, 0x1403, order); else DrawElements(5, 4, 0x1403, strip);
    }
    if (g_seen.keep) batch_keep(false);
    Disable(0x0BE2);
}
static void test_again(unsigned p, const unsigned pages[3], const char *path);
static void test_written(unsigned p, const char *path);
static unsigned g_pages[3];
// A square of 100 from (x, y) on. Each of the game's things has corners of its own
static void piece(unsigned p, unsigned picture, float x, float y, const float colour[4], int which) {
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 };
    static Vertex v[3][4];
    for (int k = 0; k < 4; k++) v[which][k] = (Vertex){ (float)(k & 1), (float)(k >> 1), 0, (float)(k & 1), (float)(k >> 1), { 255, 255, 255, 255 } };
    const float place[16] = { 200 / 960.0f, 0, 0, x / 480 - 1, 0, -200 / 544.0f, 0, 1 - y / 272, 0, 0, 1, 0, 0, 0, 0, 1 };
    UseProgram(p);
    Uniform1i(GetUniformLocation(p, "diffuseTexture"), 0);
    BindTexture(0x0DE1, picture);
    UniformMatrix4fv(GetUniformLocation(p, "matWorldViewProj"), 1, 0, place);
    Uniform4fv(GetUniformLocation(p, "diffuseColour"), 1, colour);
    VertexAttribPointer(1, 3, 0x1406, 0, sizeof(Vertex), &v[which][0].x);
    VertexAttribPointer(2, 2, 0x1406, 0, sizeof(Vertex), &v[which][0].u);
    for (unsigned i = 1; i <= 2; i++) EnableVertexAttribArray(i);
    DisableVertexAttribArray(3);
    DrawElements(4, 6, 0x1403, order);
}
static void test_many(unsigned p, const char *path) {
    static uint8_t first[sizeof g_picture];
    unsigned pages[3];
    GenTextures(3, pages);
    for (int k = 0; k < 3; k++) {
        static uint16_t pixels[16 * 16];
        for (int i = 0; i < 256; i++) pixels[i] = (uint16_t)((i % 16 + i / 16) % 5 == 0 ? 0 : k == 0 ? 0xf00f : k == 1 ? 0x0f0f : (i * 16 & 0xfff0) | 0xf);
        BindTexture(0x0DE1, pages[k]);
        TexParameterf(0x0DE1, 0x2801, 0x2600);
        TexParameterf(0x0DE1, 0x2800, 0x2600);
        TexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x8033, pixels);
    }
    batch_count();
    for (unsigned frame = 0; frame < 32; frame++) {                          // (the buffer is full after 14)
        const bool look = frame % 3 == 0;
        if (look) gpu_take_this_frame(path);
        many(p, pages, frame + 1, true);
        bench_gl_frame();
        if (!look) continue;
        take_picture();
        memcpy(first, g_picture, sizeof first);
        gpu_take_this_frame(path);
        many(p, pages, frame + 1, false);
        bench_gl_frame();
        take_picture();
        int others = 0;
        for (size_t i = 0; i < sizeof first; i++) others += abs(first[i] - g_picture[i]) > 2;
        CHECK(!others);
        if (others) printf("frame %u: %d numbers are others\n", frame, others);
    }
    const BatchCount c = batch_count();
    CHECK(c.left_out > 32 * MANY / 20 && c.joined + c.left_out == 32 * MANY && c.calls * 2 < c.joined && !c.too_many);
    printf("%u drawings: %u joined in %u calls, %u outside\n", c.drawings, c.joined, c.calls, c.left_out);
    test_again(p, pages, path);
    memcpy(g_pages, pages, sizeof g_pages);
    test_written(p, path);
}

// What was kept is shown again, from somewhere else, several frames long: the same picture as when all of it is drawn anew
static void test_again(unsigned p, const unsigned pages[3], const char *path) {
    static const float from[][3] = { { 1, 0, 0 }, { 1, 0.07f, -0.05f }, { 0.95f, -0.02f, 0.04f }, { 1.08f, 0.1f, 0 } };
    static uint8_t first[sizeof g_picture];
    CHECK(!batch_is_kept());
    for (unsigned frame = 0; frame < 24; frame++) {                          // (the buffer begins from the start again meanwhile)
        const float *f = from[frame % 4];
        g_seen.keep = true; g_seen.size = 1; g_seen.x = g_seen.y = 0;
        many(p, pages, frame + 1, true);
        bench_gl_frame();
        CHECK(batch_is_kept() && !batch_why_not_kept());
        for (int again = 0; again < 3; again++) {
            const bool look = again == 2 && frame % 5 == 0;
            if (look) gpu_take_this_frame(path);
            ClearColor(0, 0, 1, 1);
            Clear(0x4100);
            const float to[16] = { f[0], 0, 0, f[1], 0, f[0], 0, f[2], 0, 0, 1, 0, 0, 0, 0, 1 };
            batch_show_again(to);
            bench_gl_frame();
            if (!look) continue;
            take_picture();
            memcpy(first, g_picture, sizeof first);
            g_seen.keep = false; g_seen.size = f[0]; g_seen.x = f[1]; g_seen.y = f[2];
            gpu_take_this_frame(path);
            many(p, pages, frame + 1, true);
            bench_gl_frame();
            take_picture();
            int others = 0;
            for (size_t i = 0; i < sizeof first; i++) others += abs(first[i] - g_picture[i]) > 2;
            CHECK(others < 60);                  // (an edge right between two points may fall to either side)
            if (others) printf("frame %u: %d numbers are others when it is shown again\n", frame, others);
        }
    }
    g_seen.keep = false; g_seen.size = 1; g_seen.x = g_seen.y = 0;
    // What can't be shown again says so
    batch_keep(true);
    Clear(0x4100);
    batch_keep(false);
    CHECK(!batch_is_kept() && batch_why_not_kept());
    batch_keep(true);
    batch_keep(false);
    CHECK(batch_is_kept());
    unsigned t;
    GenTextures(1, &t);
    BindTexture(0x0DE1, t);
    static const uint16_t pixels[64];
    batch_keep(true);
    TexImage2D(0x0DE1, 0, 0x1908, 8, 8, 0, 0x1908, 0x8033, pixels);
    batch_keep(false);
    CHECK(!batch_is_kept());
    bench_gl_frame();
}

// The game thinks of a smaller screen than its picture has: parts of it that touch still touch, and all of it is all of it
static void test_screen(void) {
    void (*Scissor)(int, int, int, int) = (void (*)(int, int, int, int))sym_lookup("glScissor"), (*Viewport)(int, int, int, int) = (void (*)(int, int, int, int))sym_lookup("glViewport");
    int is[4], before[4];
    gl_screen(640, 368, 960, 544);
    Viewport(0, 0, 640, 368);
    glGetIntegerv(GL_VIEWPORT, is);
    CHECK(is[0] == 0 && is[1] == 0 && is[2] == 960 && is[3] == 544);
    GetIntegerv(GL_VIEWPORT, is);
    CHECK(is[2] == 640 && is[3] == 368);                                     // the game gets back what it set
    bool all = true;
    for (int x = 1; x < 640; x++) {
        Scissor(0, 0, x, 368);
        glGetIntegerv(GL_SCISSOR_BOX, before);
        Scissor(x, 0, 640 - x, 368);
        glGetIntegerv(GL_SCISSOR_BOX, is);
        all = all && before[0] == 0 && before[2] == is[0] && is[0] + is[2] == 960 && is[1] == 0 && is[3] == 544;
    }
    Scissor(-10, -10, 20, 20);                                               // partly outside, as a list that is being moved
    glGetIntegerv(GL_SCISSOR_BOX, is);
    CHECK(all && is[0] == -15 && is[2] == 30);
    gl_screen(960, 544, 960, 544);
}

// The game asks for a shape's corners again, as large as they were and without data, and writes some of them or none: the others are still there.
// (0.3.4 to 0.4.0 lost the first 24 bytes: beams of noise over the map from each of its 32 mountains.)
static void test_refill(unsigned p, const float *colour) {
    GL(void *, MapBufferOES, unsigned, unsigned);
    GL(unsigned char, UnmapBufferOES, unsigned);
    FIND(MapBufferOES); FIND(UnmapBufferOES);
    static const uint16_t order[6] = { 0, 1, 2, 2, 1, 3 };
    float corners[100], other[100];
    for (int i = 0; i < 100; i++) corners[i] = (float)(i * 3 % 77), other[i] = (float)i;
    unsigned b[2];
    GenBuffers(2, b);
    for (int drawn = 0; drawn < 2; drawn++) {                                // not in use, and just drawn from by the graphics chip itself
        BindBuffer(0x8892, b[drawn]);
        BufferData(0x8892, sizeof corners, corners, 0x88E8);
        if (drawn) {
            UseProgram(p);
            Uniform4fv(GetUniformLocation(p, "diffuseColour"), 1, colour);
            glBindBuffer(0x8892, b[drawn]);
            glVertexAttribPointer(1, 3, 0x1406, 0, 20, 0);
            glEnableVertexAttribArray(1);
            glDrawElements(4, 6, 0x1403, order);
        }
        BufferData(0x8892, sizeof corners, NULL, 0x88E8);
        float *at = MapBufferOES(0x8892, 0x88B9);
        CHECK(at && !memcmp(at, corners, sizeof corners));
        if (at) at[50] = 5000;
        UnmapBufferOES(0x8892);
        BufferData(0x8892, sizeof corners, NULL, 0x88E8);
        at = MapBufferOES(0x8892, 0x88B9);
        CHECK(at && at[50] == 5000 && !memcmp(at, corners, 50 * sizeof *at) && !memcmp(at + 51, corners + 51, 49 * sizeof *at));
        UnmapBufferOES(0x8892);
        BufferData(0x8892, sizeof other, other, 0x88E8);                     // and with data it is the new data
        at = MapBufferOES(0x8892, 0x88B9);
        CHECK(at && !memcmp(at, other, sizeof other));
        UnmapBufferOES(0x8892);
    }
    BindBuffer(0x8892, 0);
    bench_gl_frame();
}

// A frame that is written down and shown by another thread (gfx/show.c) looks the same as one that is drawn at once
static void show_written(const float to[16]) {
    CHECK(batch_written());
    batch_hand_over();
    batch_lock();
    CHECK(batch_show(to));
    vglSwapBuffers(GL_FALSE);
    batch_unlock();
}
static int others_than(const uint8_t *first) {
    int others = 0;
    for (size_t i = 0; i < sizeof g_picture; i++) others += abs(first[i] - g_picture[i]) > 2;
    return others;
}
static void test_written(unsigned p, const char *path) {
    static const float as_it_is[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    static uint8_t first[sizeof g_picture];
    void (*Scissor)(int, int, int, int) = (void (*)(int, int, int, int))sym_lookup("glScissor");
    void (*DeleteTextures)(int, const unsigned *) = (void (*)(int, const unsigned *))sym_lookup("glDeleteTextures");
    static uint16_t pixels[16 * 16];
    for (unsigned frame = 0; frame < 24; frame++) {
        const bool strips = frame % 4 == 3, cut = frame % 5 == 2, look = frame % 3 != 1;
        if (look) gpu_take_this_frame(path);                                    // as always
        if (cut) { Enable(0x0C11); Scissor(100, 50, 600, 300); }
        many(p, g_pages, frame + 1, !strips);
        if (cut) Disable(0x0C11);
        bench_gl_frame();
        if (look) { take_picture(); memcpy(first, g_picture, sizeof first); }
        CHECK(batch_split(true) && batch_write());                           // and written down
        if (cut) { Enable(0x0C11); Scissor(100, 50, 600, 300); }
        many(p, g_pages, frame + 1, !strips);
        if (cut) Disable(0x0C11);
        if (look) gpu_take_this_frame(path);
        CHECK(batch_is_written() && !batch_why_not_written());
        show_written(as_it_is);
        if (look) { take_picture(); const int n = others_than(first); CHECK(!n); if (n) printf("written frame %u: %d numbers are others\n", frame, n); }
        // Half of it written down, then something that can't be: a picture for a third place
        if (look) gpu_take_this_frame(path);
        CHECK(batch_write());
        if (cut) { Enable(0x0C11); Scissor(100, 50, 600, 300); }
        g_break = MANY / 3;
        many(p, g_pages, frame + 1, !strips);
        g_break = 0;
        if (cut) Disable(0x0C11);
        CHECK(!batch_is_written() && batch_why_not_written());
        CHECK(!batch_written());
        bench_gl_frame();
        batch_end_direct();
        if (look) { take_picture(); const int n = others_than(first); CHECK(!n); if (n) printf("half written frame %u: %d numbers are others\n", frame, n); }
        CHECK(batch_split(false));
    }
    // From somewhere else: the town goes with the map, and so does a sign over a building; a button stays
    CHECK(batch_split(true));
    const float far[16] = { 2 / 960.0f, 0, 0, -1, 0, -2 / 544.0f, 0, 1, 0, 0, 1, 0, 0, 0, 0, 1 };
    for (int i = 0; i < 256; i++) pixels[i] = 0xffff;
    unsigned white;
    GenTextures(1, &white);
    BindTexture(0x0DE1, white);
    TexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x8033, pixels);
    for (int step = 0; step < 4; step++) {
        const float x = (float)step * 30;                                    // so far the map has gone to the right
        float at[16];
        memcpy(at, far, sizeof at);
        at[3] += 2 * x / 960;
        CHECK(batch_write());
        batch_seen_from(at);
        ClearColor(0, 0, 1, 1);
        Clear(0x4100);
        const float red[4] = { 1, 0, 0, 1 }, green[4] = { 0, 1, 0, 1 }, grey[4] = { 0.5f, 0.5f, 0.5f, 1 };
        batch_keep(true);
        piece(p, white, 100 + x, 100, red, 0);
        batch_keep(false);
        piece(p, white, 130 + x, 60, green, 1);                              // the sign
        piece(p, white, 700, 400, grey, 2);                                  // the button
        if (step < 3) { show_written(as_it_is); continue; }
        gpu_take_this_frame(path);
        const float back[16] = { 1, 0, 0, -2 * 20 / 960.0f, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };           // 20 pixels to the left of where this frame has it
        show_written(back);
        take_picture();
        CHECK(is_colour(100 + 90 - 20 + 2, 180, 255, 0, 0) && is_colour(100 + 90 - 20 - 2, 180, 0, 0, 255));
        CHECK(is_colour(130 + 90 - 20 + 2, 70, 0, 255, 0) && is_colour(130 + 90 - 20 - 2, 70, 0, 0, 255));
        CHECK(is_colour(702, 410, 128, 128, 128) && is_colour(698, 410, 0, 0, 255));
    }
    // A picture that the game gives back is still there for the frame that has it
    CHECK(batch_write());
    ClearColor(0, 0, 1, 1);
    Clear(0x4100);
    piece(p, white, 50, 50, (const float[4]){ 1, 1, 0, 1 }, 0);
    DeleteTextures(1, &white);
    show_written(as_it_is);
    gpu_take_this_frame(path);
    batch_lock();
    CHECK(batch_show(as_it_is));
    vglSwapBuffers(GL_FALSE);
    batch_unlock();
    take_picture();
    CHECK(is_colour(60, 60, 255, 255, 0));
    CHECK(batch_split(false));
    bench_gl_frame();
}

int main(int argc, char **argv) {
    char path[300], kept[300], trial[300];
    snprintf(path, sizeof path, "%s/log.txt", plat_data_dir());
    log_init(path);
    const char *start = argc > 1 ? argv[1] : "first";
    snprintf(kept, sizeof kept, "%s/app/shaders.bin", plat_data_dir());
    snprintf(trial, sizeof trial, "%s/app/shaders-trial.bin", plat_data_dir());
    snprintf(path, sizeof path, "%s/app", plat_data_dir());
    mkdir(path, 0777);
    if (!strcmp(start, "damaged")) {
        FILE *f = fopen(kept, "r+b");
        CHECK(f && fseek(f, 3000, SEEK_SET) == 0 && fputc(0x77, f) == 0x77 && fputc(0x78, f) == 0x78);
        if (f) fclose(f);
    }
    sym_register_table(g_gl_syms);
    bench_gl_register();
    bench_gl_start();
    if (!strcmp(start, "first")) CHECK(g_gpu.compiles > 10 && !g_gpu.compiles_failed);
    else if (!strcmp(start, "kept")) CHECK(!g_gpu.compiles && !g_gpu.compiles_failed);
    else CHECK(g_gpu.compiles && g_gpu.compiles < 15 && !g_gpu.compiles_failed);
    CHECK(there(trial) && !there(kept));                                     // if the game crashes now, the next start makes them anew
    shaders_work();
    CHECK(!there(trial) && there(kept));
    find_functions();
    int samples = 7;
    GetIntegerv(0x80A9, &samples);
    CHECK(samples == 0);

    // The four programs of the title, one more of the town
    unsigned colour = program("#define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n ", k_vsh, k_fsh);
    unsigned vertex = program("#define DIFFUSEVERTEX 1\n #define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n #define ALPHA_TEST 1\n ", k_vsh, k_fsh);
    unsigned texture = program("#define DIFFUSETEXTURE 1\n #define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n ", k_vsh, k_fsh);
    unsigned text = program("#define DIFFUSETEXTURE 1\n #define DIFFUSEVERTEX 1\n #define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n #define ALPHA_TEST 1\n ", k_vsh, k_fsh);
    CHECK(colour && vertex && texture && text);
    unsigned long before = g_gpu.compiles;
    CHECK(program("#define DIFFUSEVERTEX 1\n #define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n ", k_vsh, k_fsh));
    CHECK(g_gpu.compiles == before);                                   // made at the start already
    // Another shader file, which goes through vitaGL's translator; and one new file with the vertex shader we know
    static const char v[] = "attribute vec4 position;\nuniform mat4 matWorldViewProj;\nvoid main()\n{\n    gl_Position = vec4(position.xyz, 1) * matWorldViewProj;\n}\n";
    static const char f[] = "uniform lowp vec4 diffuseColour;\nvoid main()\n{\n    gl_FragColor = diffuseColour;\n}\n";
    unsigned other = program("#define ANYTHING 1\n ", v, f), mixed = program("#define ANYTHING 1\n ", v, f);
    CHECK(other && mixed && !program("#define ANYTHING 1\n ", "", f));   // no text for both: there is nothing to make it from

    // A texture as the game has them: 4444, half transparent green on the left, white on the right
    static uint16_t pixels[16 * 16];
    for (int i = 0; i < 256; i++) pixels[i] = i % 16 < 8 ? 0x0f08 : 0xffff;
    unsigned t;
    GenTextures(1, &t);
    BindTexture(0x0DE1, t);
    TexParameterf(0x0DE1, 0x2801, 0x2600);
    TexParameterf(0x0DE1, 0x2800, 0x2600);
    TexImage2D(0x0DE1, 0, 0x1908, 16, 16, 0, 0x1908, 0x8033, pixels);

    const float red[4] = { 1, 0, 0, 1 }, half[4] = { 1, 1, 1, 0.5f };
    snprintf(path, sizeof path, "%s/picture.ppm", plat_data_dir());
    for (int frame = 0; frame < 3; frame++) {
        if (frame == 0) gpu_take_this_frame(path);
        ClearColor(0, 0, 1, 1);
        Clear(0x4100);
        square(colour, 0, 0, NULL, red, -1);
        square(mixed, 120, 0, NULL, red, -1);
        square(vertex, 240, 0, (const uint8_t[4]){ 255, 128, 0, 255 }, red, 0.1f);        // the vertex colour counts alone
        square(vertex, 360, 0, (const uint8_t[4]){ 255, 128, 0, 10 }, red, 0.1f);         // the alpha test takes it away
        square(texture, 0, 120, NULL, red, -1);
        square(text, 120, 120, (const uint8_t[4]){ 128, 255, 255, 255 }, half, 0.1f);
        square(other, 240, 120, NULL, red, -1);
        bench_gl_frame();
    }
    take_picture();
    CHECK(is_colour(900, 500, 0, 0, 255));
    CHECK(is_colour(50, 50, 255, 0, 0) && is_colour(170, 50, 255, 0, 0) && is_colour(290, 50, 255, 128, 0) && is_colour(410, 50, 0, 0, 255));
    CHECK(is_colour(20, 170, 0, 0, 0) && is_colour(80, 170, 255, 0, 0));                 // green * red, white * red
    CHECK(is_colour(140, 170, 0, 255, 0) && is_colour(200, 170, 128, 255, 255) && is_colour(290, 170, 255, 0, 0));
    CHECK(is_colour(105, 50, 0, 0, 255));                                                 // between the squares

    test_refill(texture, red);
    // Pieces from all over a buffer of 400 KB, and all of them with one layout
    unsigned buffer = building_buffer();
    unsigned long layouts = g_gpu.layouts;
    gpu_take_this_frame(path);
    for (int frame = 0; frame < 3; frame++) {
        Clear(0x4100);
        const int pieces[] = { 0, 163, 1000, 4999 };          // 0, 13, 80 and 400 KB into it
        for (int i = 0; i < 4; i++) building(texture, red, buffer, pieces[i]);
        bench_gl_frame();
    }
    take_picture();
    CHECK(is_colour(70, 50, 255, 0, 0));
    CHECK(is_colour(163 % 9 * 100 + 70, 163 / 9 % 5 * 100 + 50, 255, 0, 0));
    CHECK(is_colour(1000 % 9 * 100 + 70, 1000 / 9 % 5 * 100 + 50, 255, 0, 0));
    CHECK(is_colour(4999 % 9 * 100 + 70, 4999 / 9 % 5 * 100 + 50, 255, 0, 0));
    for (int i = 0; i < PIECES; i += 7) building(texture, red, buffer, i);
    CHECK(g_gpu.layouts <= layouts + 1);
    bench_gl_frame();

    // A small picture added to a big sheet that is on the screen: it shows, and no other sheet is made for it
    static uint16_t sheet[1024 * 1024];
    unsigned big;
    GenTextures(1, &big);
    BindTexture(0x0DE1, big);
    TexParameterf(0x0DE1, 0x2801, 0x2600);
    TexParameterf(0x0DE1, 0x2800, 0x2600);
    TexImage2D(0x0DE1, 0, 0x1908, 1024, 1024, 0, 0x1908, 0x8033, sheet);
    for (int i = 0; i < 1024 * 1024; i++) sheet[i] = 0xffff;
    square(texture, 0, 0, NULL, red, -1);
    bench_gl_frame();
    unsigned room = bench_gl_video_free();
    gpu_take_this_frame(path);
    for (int frame = 0; frame < 3; frame++) {
        Clear(0x4100);
        square(texture, 0, 0, NULL, red, -1);
        TexSubImage2D(0x0DE1, 0, 512, 0, 512, 1024, 0x1908, 0x8033, sheet);
        square(texture, 120, 0, NULL, red, -1);
        CHECK(bench_gl_video_free() == room);
        bench_gl_frame();
    }
    take_picture();
    CHECK(is_colour(200, 50, 255, 0, 0));
    BindTexture(0x0DE1, t);

    test_many(texture, path);
    BindTexture(0x0DE1, t);

    // The compiler gives nothing back any more, as on the Vita in 0.2.4: a program that isn't there draws nothing
    g_gpu_fail_shaders = true;
    unsigned known = program("#define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n ", k_vsh, k_fsh);
    CHECK(known);                                                      // still there from the start
    unsigned gone = program("#define BLENDTEXTURE 1\n #define DIFFUSETEXTURE 1\n ", k_vsh, k_fsh);
    CHECK(!gone);
    // An effect whose text can't be made is left out: the plain shader with the same options does it
    unsigned plain = program("#define DIFFUSETEXTURE 1\n #define DIFFUSEUNIFORM 1\n #define CONSTANT 1\n ", k_vsh, f);
    CHECK(plain);
    unsigned long draws = g_gpu.draws;
    square(known + 1, 0, 0, NULL, red, -1);                                 // the number of the one that failed
    for (unsigned p = plain + 1; p < plain + 5; p++) square(p, 0, 0, NULL, red, -1);         // and numbers never given out
    CHECK(g_gpu.draws == draws);
    square(known, 0, 0, NULL, red, -1);
    square(plain, 0, 0, NULL, red, -1);
    CHECK(g_gpu.draws == draws + 2);
    bench_gl_frame();
    CHECK(!g_gpu_problems);

    test_screen();
    printf("graphics (%s start): %d passed, %d failed\n", start, g_pass, g_fail);
    return g_fail != 0;
}
