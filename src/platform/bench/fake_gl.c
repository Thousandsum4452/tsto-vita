// The bench has no GPU: these OpenGL ES 2 stand-ins accept every call, hand out object names,
// report every shader and program as compiled/linked, and count draw calls so a bench run can say
// whether the game is drawing. Shader sources are kept to report their sizes.
#include "../../core/log.h"
#include "fake.h"
#include "../../android/bionic.h"
#include <string.h>

static unsigned g_next_name = 1;
FakeGlStats g_fake_gl;

void glActiveTexture(unsigned t) { (void)t; }
void glAttachShader(unsigned p, unsigned s) { (void)p; (void)s; }
void glBindAttribLocation(unsigned p, unsigned i, const char *n) { (void)p; (void)i; (void)n; }
void glBindBuffer(unsigned t, unsigned b) { (void)t; (void)b; }
void glBindTexture(unsigned t, unsigned x) { (void)t; (void)x; }
void glBlendFunc(unsigned s, unsigned d) { (void)s; (void)d; }
void glBufferData(unsigned t, long n, const void *d, unsigned u) { (void)t; (void)d; (void)u; g_fake_gl.buffer_bytes += (unsigned long)n; }
void glClear(unsigned m) { (void)m; g_fake_gl.clears++; }
void glClearColor(float r, float g, float b, float a) { g_fake_gl.clear_color[0] = r; g_fake_gl.clear_color[1] = g; g_fake_gl.clear_color[2] = b; g_fake_gl.clear_color[3] = a; }
void glCompileShader(unsigned s) { (void)s; g_fake_gl.shaders++; }
unsigned glCreateProgram(void) { g_fake_gl.programs++; return g_next_name++; }
unsigned glCreateShader(unsigned t) { (void)t; return g_next_name++; }
void glCullFace(unsigned m) { (void)m; }
void glDeleteBuffers(int n, const unsigned *b) { (void)n; (void)b; }
void glDeleteProgram(unsigned p) { (void)p; }
void glDeleteShader(unsigned s) { (void)s; }
void glDeleteTextures(int n, const unsigned *t) { (void)n; (void)t; }
void glDisable(unsigned c) { (void)c; }
void glDisableVertexAttribArray(unsigned i) { (void)i; }
void glDrawArrays(unsigned m, int f, int c) { (void)m; (void)f; (void)c; g_fake_gl.draws++; }
void glDrawElements(unsigned m, int c, unsigned t, const void *i) { (void)m; (void)c; (void)t; (void)i; g_fake_gl.draws++; }
void glEnable(unsigned c) { (void)c; }
void glEnableVertexAttribArray(unsigned i) { (void)i; }
void glFrontFace(unsigned m) { (void)m; }
void glGenBuffers(int n, unsigned *b) { for (int i = 0; i < n; i++) b[i] = g_next_name++; }
void glGenTextures(int n, unsigned *t) { for (int i = 0; i < n; i++) t[i] = g_next_name++; g_fake_gl.textures += (unsigned)n; }
void glGetIntegerv(unsigned p, int *v) {
    switch (p) {
    case 0x0D33: *v = 4096; break;               // GL_MAX_TEXTURE_SIZE
    case 0x8869: *v = 16; break;                 // GL_MAX_VERTEX_ATTRIBS
    case 0x8872: case 0x8B4D: case 0x8B4C: *v = 16; break;   // texture image units
    case 0x8DFB: *v = 256; break;                // GL_MAX_VERTEX_UNIFORM_VECTORS
    case 0x8DFD: *v = 64; break;                 // GL_MAX_FRAGMENT_UNIFORM_VECTORS
    case 0x8DFC: *v = 8; break;                  // GL_MAX_VARYING_VECTORS
    case 0x0BA2: v[0] = v[1] = 0; v[2] = 960; v[3] = 544; break;   // GL_VIEWPORT
    case 0x8CA6: case 0x8CA7: *v = 0; break;     // framebuffer / renderbuffer bindings
    default: *v = 0; LOGD("fake-gl", "glGetIntegerv(%#x) -> 0", p); break;
    }
}
void glGetProgramiv(unsigned p, unsigned n, int *v) { (void)p; *v = (n == 0x8B82 || n == 0x8B83) ? 1 : 0; }   // LINK/VALIDATE_STATUS
void glGetShaderiv(unsigned s, unsigned n, int *v) { (void)s; *v = n == 0x8B81 ? 1 : 0; }                      // COMPILE_STATUS
int glGetUniformLocation(unsigned p, const char *n) { (void)p; (void)n; return (int)(g_next_name++ & 0xffff); }
void glLineWidth(float w) { (void)w; }
void glLinkProgram(unsigned p) { (void)p; }
static unsigned char g_map_buf[4 << 20];
void *glMapBufferOES(unsigned t, unsigned a) { (void)t; (void)a; return g_map_buf; }
void glScissor(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }
void glShaderSource(unsigned s, int n, const char *const *src, const int *len) {
    (void)s;
    for (int i = 0; i < n; i++) g_fake_gl.shader_bytes += len && len[i] >= 0 ? (unsigned long)len[i] : strlen(src[i]);
}
void glTexImage2D(unsigned t, int l, int f, int w, int h, int b, unsigned fm, unsigned ty, const void *p) {
    (void)t; (void)l; (void)f; (void)b; (void)fm; (void)ty; (void)p;
    g_fake_gl.tex_uploads++;
    g_fake_gl.tex_pixels += (unsigned long)w * (unsigned long)h;
}
void glTexParameterf(unsigned t, unsigned n, float v) { (void)t; (void)n; (void)v; }
void glTexSubImage2D(unsigned t, int l, int x, int y, int w, int h, unsigned f, unsigned ty, const void *p) {
    (void)t; (void)l; (void)x; (void)y; (void)f; (void)ty; (void)p;
    g_fake_gl.tex_uploads++;
    g_fake_gl.tex_pixels += (unsigned long)w * (unsigned long)h;
}
void glUniform1f(int l, float v) { (void)l; (void)v; }
void glUniform1fv(int l, int n, const float *v) { (void)l; (void)n; (void)v; }
void glUniform1i(int l, int v) { (void)l; (void)v; }
void glUniform2fv(int l, int n, const float *v) { (void)l; (void)n; (void)v; }
void glUniform3fv(int l, int n, const float *v) { (void)l; (void)n; (void)v; }
void glUniform4fv(int l, int n, const float *v) { (void)l; (void)n; (void)v; }
void glUniformMatrix4fv(int l, int n, unsigned char t, const float *v) { (void)l; (void)n; (void)t; (void)v; }
unsigned char glUnmapBufferOES(unsigned t) { (void)t; return 1; }
void glUseProgram(unsigned p) { (void)p; }
void glValidateProgram(unsigned p) { (void)p; }
void glVertexAttribPointer(unsigned i, int s, unsigned t, unsigned char n, int st, const void *p) { (void)i; (void)s; (void)t; (void)n; (void)st; (void)p; }
void glViewport(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; }

const SymEntry g_gl_bench_syms[] = { SYM(glMapBufferOES), SYM(glUnmapBufferOES), SYM(glValidateProgram), SYM_END };
void glReadPixels(int x, int y, int w, int h, unsigned f, unsigned t, void *d) { (void)x; (void)y; (void)f; (void)t; memset(d, 0, (size_t)w * (size_t)h * 4); }

// What gl_vita.c does for the game's own pictures: nothing is seen here
#include "../../gfx/gl_vita.h"
bool gl_save_screen(const char *path) { (void)path; return false; }
uint32_t gl_picture_key(const void *dots, size_t bytes) { (void)dots; return (uint32_t)bytes | 1; }
void gl_sharpen(uint32_t key) { (void)key; }
void gl_replace(uint32_t key, int w, int h, GlMake make) { (void)key; (void)w; (void)h; (void)make; }
