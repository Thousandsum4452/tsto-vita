// The game's OpenGL ES 2 imports. On the Vita they go to vitaGL, on the bench to a stand-in that
// only counts (src/platform/bench/fake_gl.c). Functions with float arguments get softfp wrappers.
// Prototypes are written out here (only float vs. integer matters for the calling convention).
// Generated once from tools/imports_needed.txt; edit by hand from now on. glMapBufferOES and
// glUnmapBufferOES are named differently on each side, and vitaGL has no glValidateProgram: gl_vita.c
// and the bench's fake_gl.c add those.
#include "../android/bionic.h"

void glActiveTexture(unsigned);
void glAttachShader(unsigned, unsigned);
void glBindAttribLocation(unsigned, unsigned, const char*);
void glBindBuffer(unsigned, unsigned);
void glBindTexture(unsigned, unsigned);
void glBlendFunc(unsigned, unsigned);
void glBufferData(unsigned, long, const void*, unsigned);
void glClear(unsigned);
void glClearColor(float, float, float, float);
SFP static void sfp_glClearColor(float a0, float a1, float a2, float a3) { glClearColor(a0, a1, a2, a3); }
void glCompileShader(unsigned);
unsigned glCreateProgram(void);
unsigned glCreateShader(unsigned);
void glCullFace(unsigned);
void glDeleteBuffers(int, const unsigned*);
void glDeleteProgram(unsigned);
void glDeleteShader(unsigned);
void glDeleteTextures(int, const unsigned*);
void glDisable(unsigned);
void glDisableVertexAttribArray(unsigned);
void glDrawArrays(unsigned, int, int);
void glDrawElements(unsigned, int, unsigned, const void*);
void glEnable(unsigned);
void glEnableVertexAttribArray(unsigned);
void glFrontFace(unsigned);
void glGenBuffers(int, unsigned*);
void glGenTextures(int, unsigned*);
void glGetIntegerv(unsigned, int*);
void glGetProgramiv(unsigned, unsigned, int*);
void glGetShaderiv(unsigned, unsigned, int*);
int glGetUniformLocation(unsigned, const char*);
void glLineWidth(float);
SFP static void sfp_glLineWidth(float a0) { glLineWidth(a0); }
void glLinkProgram(unsigned);
void glScissor(int, int, int, int);
void glShaderSource(unsigned, int, const char*const*, const int*);
void glTexImage2D(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
void glTexParameterf(unsigned, unsigned, float);
SFP static void sfp_glTexParameterf(unsigned a0, unsigned a1, float a2) { glTexParameterf(a0, a1, a2); }
void glTexSubImage2D(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
void glUniform1f(int, float);
SFP static void sfp_glUniform1f(int a0, float a1) { glUniform1f(a0, a1); }
void glUniform1fv(int, int, const float*);
void glUniform1i(int, int);
void glUniform2fv(int, int, const float*);
void glUniform3fv(int, int, const float*);
void glUniform4fv(int, int, const float*);
void glUniformMatrix4fv(int, int, unsigned char, const float*);
void glUseProgram(unsigned);
void glVertexAttribPointer(unsigned, int, unsigned, unsigned char, int, const void*);
void glViewport(int, int, int, int);

const SymEntry g_gl_syms[] = {
    SYM(glActiveTexture),
    SYM(glAttachShader),
    SYM(glBindAttribLocation),
    SYM(glBindBuffer),
    SYM(glBindTexture),
    SYM(glBlendFunc),
    SYM(glBufferData),
    SYM(glClear),
    SYM_AS("glClearColor", sfp_glClearColor),
    SYM(glCompileShader),
    SYM(glCreateProgram),
    SYM(glCreateShader),
    SYM(glCullFace),
    SYM(glDeleteBuffers),
    SYM(glDeleteProgram),
    SYM(glDeleteShader),
    SYM(glDeleteTextures),
    SYM(glDisable),
    SYM(glDisableVertexAttribArray),
    SYM(glDrawArrays),
    SYM(glDrawElements),
    SYM(glEnable),
    SYM(glEnableVertexAttribArray),
    SYM(glFrontFace),
    SYM(glGenBuffers),
    SYM(glGenTextures),
    SYM(glGetIntegerv),
    SYM(glGetProgramiv),
    SYM(glGetShaderiv),
    SYM(glGetUniformLocation),
    SYM_AS("glLineWidth", sfp_glLineWidth),
    SYM(glLinkProgram),
    SYM(glScissor),
    SYM(glShaderSource),
    SYM(glTexImage2D),
    SYM_AS("glTexParameterf", sfp_glTexParameterf),
    SYM(glTexSubImage2D),
    SYM_AS("glUniform1f", sfp_glUniform1f),
    SYM(glUniform1fv),
    SYM(glUniform1i),
    SYM(glUniform2fv),
    SYM(glUniform3fv),
    SYM(glUniform4fv),
    SYM(glUniformMatrix4fv),
    SYM(glUseProgram),
    SYM(glVertexAttribPointer),
    SYM(glViewport),
    SYM_END
};
