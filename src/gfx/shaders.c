// The game's shaders, written for the Vita and made before the game starts.
//
// The game has one shader, "UberShader" (core/res-core/UberShader.vsh and .fsh, GLSL ES), with eight options that it
// switches with #define lines in front of the text. It makes a program from it the first time it needs a combination:
// two on the loading screen, two more at the title, more in the town. vitaGL can translate that text and have the
// Vita's compiler (libshacccg.suprx) compile it on the spot, but that makes the picture stand still each time, and a
// failure hits in the middle of the game, as at the title in 0.2.4 (why: libc_pthread.c).
//
// So this file has the same shader in the Vita's own language (Cg), and shaders_prepare() makes the usual combinations
// right after the graphics start. When the game brings its text, it gets ours. If one of ours can't be made, or if the
// text is another shader, the game's own text goes to vitaGL: the scripts bring six effects (colorize.fsh and others)
// that take the place of UberShader.fsh for some things in the town. An effect that can't be made is left out: the
// thing is then drawn with the plain shader.
#include "shaders.h"
#include "batch.h"
#include "gl_vita.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../platform/platform.h"
#include <vitaGL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

// ---- the shader -------------------------------------------------------------------------------------------------
// The names of the attributes and uniforms are the game's: it looks them up by name.
static const char k_vertex[] =
    "varying in float4 position;\n"
    "uniform float4x4 matWorldViewProj;\n"
    "varying out float4 o_position : POSITION;\n"
    "#ifdef ANY_TEXTURE\n"
    "varying in float2 uvs;\n"
    "varying out float2 v_place : TEXCOORD0;\n"
    "#endif\n"
    "#ifdef VERTEX_COLOUR\n"
    "varying in float4 colourRGBA;\n"
    "varying out float4 v_colour : TEXCOORD1;\n"
    "#endif\n"
    "void main()\n"
    "{\n"
    "    o_position = mul(matWorldViewProj, float4(position.xyz, 1.0f));\n"
    "#ifdef ANY_TEXTURE\n"
    "    v_place = uvs;\n"
    "#endif\n"
    "#ifdef VERTEX_COLOUR\n"
    "    v_colour = colourRGBA;\n"
    "#endif\n"
    "}\n";

// A picture's colours are as dark as it is solid (it is added to what shines through). The squeezed ones have them in full, and that is made up for here:
// fullColour is 1 for those and 0 for all others (batch.c). Without squeezed pages the shaders are what they always were
static const char k_fragment[] =
    "#ifdef ANY_TEXTURE\n"
    "varying in float2 v_place : TEXCOORD0;\n"
    "#endif\n"
    "#ifdef TEXTURE\n"
    "uniform sampler2D diffuseTexture;\n"
    "#ifdef SQUEEZED_PAGES\n"
    "uniform float fullColour;\n"
    "#endif\n"
    "#endif\n"
    "#ifdef VERTEX_COLOUR\n"
    "varying in float4 v_colour : TEXCOORD1;\n"
    "#endif\n"
    "#ifdef COLOUR\n"
    "uniform float4 diffuseColour;\n"
    "#endif\n"
    "#ifdef ALPHA_TEST\n"
    "uniform float gAlphaTestVal;\n"
    "#endif\n"
    "#ifdef SECOND_TEXTURE\n"
    "uniform sampler2D blendTexture;\n"
    "#endif\n"
    "varying out float4 o_colour : COLOR;\n"
    "void main()\n"
    "{\n"
    "    float4 c = float4(1.0f, 1.0f, 1.0f, 1.0f);\n"
    "#ifdef TEXTURE\n"
    "    c = tex2D(diffuseTexture, v_place);\n"
    "#ifdef SQUEEZED_PAGES\n"
    "    c.xyz = c.xyz * (1.0f - fullColour + fullColour * c.w);\n"
    "#endif\n"
    "#ifdef TEXTURE_IS_ALPHA\n"
    "    c.xyz = float3(1.0f, 1.0f, 1.0f);\n"
    "#endif\n"
    "#endif\n"
    "#ifdef VERTEX_COLOUR\n"
    "    c = c * v_colour;\n"
    "#endif\n"
    "#ifdef COLOUR\n"
    "    c = c * diffuseColour;\n"
    "#endif\n"
    "#ifdef ALPHA_TEST\n"
    "    if (c.w < gAlphaTestVal)\n"
    "        discard;\n"
    "#endif\n"
    "#ifdef SECOND_TEXTURE\n"
    "    float4 b = tex2D(blendTexture, v_place);\n"
    "#ifdef SECOND_IS_ALPHA\n"
    "    b.xyz = float3(1.0f, 1.0f, 1.0f);\n"
    "#endif\n"
    "    c = c + b * 0.30f - 0.15f;\n"
    "    c.w = c.w * b.w;\n"
    "#endif\n"
    "    o_colour = c;\n"
    "}\n";

// The options: the game's #define, and what it is called here
enum { TEXTURE = 1, VERTEX_COLOUR = 2, COLOUR = 4, ALPHA_TEST = 8, SECOND_TEXTURE = 16, TEXTURE_IS_ALPHA = 32,
       SECOND_IS_ALPHA = 64, COMBINATIONS = 128 };
static const struct { const char *game, *ours; } k_option[] = {
    { "DIFFUSETEXTURE", "TEXTURE" },       { "DIFFUSEVERTEX", "VERTEX_COLOUR" }, { "DIFFUSEUNIFORM", "COLOUR" },
    { "ALPHA_TEST", "ALPHA_TEST" },        { "BLENDTEXTURE", "SECOND_TEXTURE" },
    { "USING_SINGLE_COMPONENT_DIFFUSE_TEXTURE", "TEXTURE_IS_ALPHA" },
    { "USING_SINGLE_COMPONENT_BLEND_TEXTURE", "SECOND_IS_ALPHA" },
};
enum { OPTIONS = sizeof k_option / sizeof k_option[0] };

// What the title and the town were seen to use on the PC bench come first, then their neighbours
static const uint8_t k_usual[] = {
    TEXTURE | COLOUR, VERTEX_COLOUR | ALPHA_TEST, COLOUR, TEXTURE | VERTEX_COLOUR | COLOUR | ALPHA_TEST, VERTEX_COLOUR,
    TEXTURE, TEXTURE | VERTEX_COLOUR, TEXTURE | VERTEX_COLOUR | COLOUR, TEXTURE | COLOUR | ALPHA_TEST,
    TEXTURE | VERTEX_COLOUR | ALPHA_TEST, COLOUR | ALPHA_TEST,
};

// Options that change nothing in this combination are taken out, so that equal shaders are made once.
// Without a texture the vertex colour counts alone, as in the game's text.
static unsigned plain(unsigned what) {
    if (!(what & TEXTURE)) {
        what &= ~TEXTURE_IS_ALPHA;
        if (what & VERTEX_COLOUR) what &= ~COLOUR;
    }
    if (!(what & SECOND_TEXTURE)) what &= ~SECOND_IS_ALPHA;
    return what;
}

static const char *name_of(unsigned what, char *s, size_t n) {
    s[0] = 0;
    for (int i = 0; i < OPTIONS; i++)
        if (what & 1u << i) snprintf(s + strlen(s), n - strlen(s), "%s%s", s[0] ? " " : "", k_option[i].ours);
    return s[0] ? s : "white";
}

// ---- making them --------------------------------------------------------------------------------------------------
typedef struct { GLuint id; bool tried; } Made;
static Made g_vertex[4];                 // [any texture] + 2 * [vertex colour]
static Made g_fragment[COMBINATIONS];

static bool compiled(GLuint s) {
    GLint ok = 0;
    glCompileShader(s);
    glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    return ok;
}

// The compiler takes 2.4 seconds for the usual ones. What it made is kept in <data>/app/shaders.bin for the next start: for each a head,
// then what vitaGL needs to take it back. While they are new or just taken back the file is called shaders-trial.bin; it gets its name (back)
// when the game has drawn with them for a while (shaders_work()). So a start that ends badly is followed by one that makes them anew.
#define KEPT_MAGIC "TSTOshd1"
typedef struct { uint32_t text, size, crc; } KeptHead;   // text: a number for what it was made from
enum { MOST_KEPT = 48, MOST_SIZE = 64 << 10 };
static struct { KeptHead h; uint8_t *data; } g_kept[MOST_KEPT];
static int g_nkept, g_taken_back;
static bool g_more;                      // than there are in the file

static void kept_path(char *out, size_t n, bool trial) { snprintf(out, n, "%s/app/shaders%s.bin", plat_data_dir(), trial ? "-trial" : ""); }

static void read_kept(void) {
    char path[300], trial[300], magic[8];
    kept_path(path, sizeof path, false);
    kept_path(trial, sizeof trial, true);
    remove(trial);
    int h = plat_open(path, false);
    if (h < 0) return;
    bool ok = plat_read(h, magic, 8) == 8 && !memcmp(magic, KEPT_MAGIC, 8);
    KeptHead head;
    while (ok && g_nkept < MOST_KEPT && plat_read(h, &head, sizeof head) == sizeof head) {
        uint8_t *data = head.size && head.size <= MOST_SIZE ? malloc(head.size) : NULL;
        ok = data && plat_read(h, data, head.size) == (int)head.size && (uint32_t)crc32(0, data, head.size) == head.crc;
        if (!ok) { free(data); LOGW("gl", "%s is damaged: the rest is made again", path); break; }
        g_kept[g_nkept].h = head;
        g_kept[g_nkept++].data = data;
    }
    plat_close(h);
    rename(path, trial);
}

void shaders_work(void) {
    char path[300], trial[300];
    kept_path(path, sizeof path, false);
    kept_path(trial, sizeof trial, true);
    rename(trial, path);
}

static void write_kept(void) {
    char path[300];
    kept_path(path, sizeof path, true);
    if (!g_more) return;
    g_more = false;
    size_t n = 8;
    for (int i = 0; i < g_nkept; i++) n += sizeof(KeptHead) + g_kept[i].h.size;
    uint8_t *all = malloc(n), *at = all;
    int h = all ? plat_open(path, true) : -1;
    if (h >= 0) {
        memcpy(at, KEPT_MAGIC, 8);
        at += 8;
        for (int i = 0; i < g_nkept; i++) {
            memcpy(at, &g_kept[i].h, sizeof(KeptHead));
            memcpy(at + sizeof(KeptHead), g_kept[i].data, g_kept[i].h.size);
            at += sizeof(KeptHead) + g_kept[i].h.size;
        }
        bool ok = plat_write(h, all, n) == (int)n;
        plat_close(h);
        if (!ok) remove(path);
    }
    free(all);
}

static void keep(GLuint s, uint32_t text) {
    uint8_t *data = g_nkept < MOST_KEPT ? malloc(MOST_SIZE) : NULL;
    GLsizei size = 0;
    if (!data) return;
    vglGetShaderBinary(s, MOST_SIZE, &size, data);
    if (size <= 0 || size > MOST_SIZE) { free(data); return; }
    g_kept[g_nkept].h = (KeptHead){ text, (uint32_t)size, (uint32_t)crc32(0, data, (uInt)size) };
    uint8_t *fitting = realloc(data, (size_t)size);
    g_kept[g_nkept++].data = fitting ? fitting : data;
    g_more = true;
}

static bool take_back(GLuint s, uint32_t text) {
    GLint ok = 0;
    for (int i = 0; i < g_nkept && !ok; i++) {
        if (g_kept[i].h.text != text) continue;
        glShaderBinary(1, &s, 0, g_kept[i].data, (GLsizei)g_kept[i].h.size);
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    }
    g_taken_back += ok != 0;
    return ok;
}

static GLuint make(GLenum type, unsigned what, const char *text) {
    char defines[320] = "", name[120], label[160];
    for (int i = 0; i < OPTIONS; i++)
        if (what & 1u << i) snprintf(defines + strlen(defines), sizeof defines - strlen(defines), "#define %s 1\n", k_option[i].ours);
    if (what & (TEXTURE | SECOND_TEXTURE)) snprintf(defines + strlen(defines), sizeof defines - strlen(defines), "#define ANY_TEXTURE 1\n");
    if (gl_squeezes() && type == GL_FRAGMENT_SHADER && what & TEXTURE) snprintf(defines + strlen(defines), sizeof defines - strlen(defines), "#define SQUEEZED_PAGES 1\n");
    snprintf(label, sizeof label, "%s shader: %s", type == GL_VERTEX_SHADER ? "vertex" : "fragment", name_of(what, name, sizeof name));

    GLuint s = glCreateShader(type == GL_VERTEX_SHADER ? GL_CG_VERTEX_SHADER_EXT : GL_CG_FRAGMENT_SHADER_EXT);
    uint32_t number = (uint32_t)crc32(crc32(type == GL_VERTEX_SHADER, (const Bytef *)defines, (uInt)strlen(defines)), (const Bytef *)text, (uInt)strlen(text));
    if (take_back(s, number)) return s;
    const char *parts[] = { defines, text };
    glShaderSource(s, 2, parts, NULL);
    if (compiled(s)) { keep(s, number); return s; }          // when not, the compiler's reasons are in the log already ([vitagl])
    LOGE("gl", "the shader compiler gave nothing back for the %s", label);
    glReleaseShaderCompiler();                   // once more with a freshly loaded compiler
    if (compiled(s)) { LOGW("gl", "it worked the second time, with the compiler started again"); return s; }
    LOGE("gl", "nor with the compiler started again");
    glDeleteShader(s);
    return 0;
}

static GLuint vertex_for(unsigned what) {
    Made *m = &g_vertex[!!(what & (TEXTURE | SECOND_TEXTURE)) + 2 * !!(what & VERTEX_COLOUR)];
    if (!m->tried) { m->tried = true; m->id = make(GL_VERTEX_SHADER, what & (TEXTURE | SECOND_TEXTURE | VERTEX_COLOUR), k_vertex); }
    return m->id;
}

static GLuint fragment_for(unsigned what) {
    Made *m = &g_fragment[what];
    if (!m->tried) { m->tried = true; m->id = make(GL_FRAGMENT_SHADER, what, k_fragment); }
    return m->id;
}

int shaders_prepare(void) {
    uint64_t t0 = plat_ms();
    int failed = 0, n = sizeof k_usual;
    read_kept();
    for (int i = 0; i < n; i++) failed += !vertex_for(k_usual[i]) || !fragment_for(k_usual[i]);
    write_kept();
    LOGI("gl", "the shaders are made: %d of %d in %llu ms; %d parts were kept from the last start", n - failed, n, (unsigned long long)(plat_ms() - t0), g_taken_back);
    return failed;
}

// ---- the game's side ------------------------------------------------------------------------------------------------
// The game makes a program like this (libscorpio 0x1364fec): two shaders, each from its #define lines and the text of a
// file; both attached; three attributes named; linked. Its shader numbers are places in this table. vitaGL only gets
// shaders when both of a program are known: both ours, or both the game's own, because they have to fit together.
typedef struct {
    GLenum type;                 // 0: this place is free
    char *text;                  // everything the game gave
    unsigned what;               // the options in it
    bool known;                  // it is the shader that is written above
} GameShader;
enum { FIRST = 1000, PLACES = 64 };
static GameShader g_game[PLACES];

static GameShader *game_shader(GLuint s) { return s - FIRST < PLACES && g_game[s - FIRST].type ? &g_game[s - FIRST] : NULL; }

static GLuint create_shader(GLenum type) {
    for (int i = 0; i < PLACES; i++) {
        if (g_game[i].type) continue;
        g_game[i] = (GameShader){ .type = type };
        return FIRST + i;
    }
    LOGE("gl", "no room for another shader");
    return 0;
}

static unsigned read_options(const char *text) {
    unsigned what = 0;
    for (const char *p = strstr(text, "#define "); p; p = strstr(p + 8, "#define ")) {
        size_t len = strcspn(p + 8, " \r\n");
        for (int k = 0; k < OPTIONS; k++)
            if (strlen(k_option[k].game) == len && !strncmp(p + 8, k_option[k].game, len)) what |= 1u << k;
    }
    return what;
}

// Is this file the shader that is written above? By its checksum (4.69.5). An empty text is a file the game couldn't
// open: it doesn't check that. Ours is what it wanted.
static bool is_known(GLenum type, const char *file) {
    if (!*file) { LOGE("gl", "the game could not read its shader file in core/res-core: ours is used"); return true; }
    return crc32(0, (const Bytef *)file, (uInt)strlen(file)) == (type == GL_VERTEX_SHADER ? 0xfc622cddu : 0x77957a58u);
}

static void shader_source(GLuint s, GLsizei n, const GLchar *const *text, const GLint *lengths) {
    GameShader *g = game_shader(s);
    if (!g || n < 1) return;
    size_t len = 0, at = 0;
    for (GLsizei i = 0; i < n; i++) len += lengths && lengths[i] >= 0 ? (size_t)lengths[i] : strlen(text[i]);
    free(g->text);
    g->text = malloc(len + 1);
    for (GLsizei i = 0; i < n; i++) {
        size_t l = lengths && lengths[i] >= 0 ? (size_t)lengths[i] : strlen(text[i]);
        memcpy(g->text + at, text[i], l);
        at += l;
    }
    g->text[len] = 0;
    g->what = plain(read_options(g->text));
    g->known = !lengths && is_known(g->type, text[n - 1]);
}

static void compile_shader(GLuint s) { (void)s; }          // done at the start, or when the program is linked

static void get_shader(GLuint s, GLenum what, GLint *out) {
    const GameShader *g = game_shader(s);
    if (what == GL_COMPILE_STATUS) *out = g && g->text;
    else if (what == GL_SHADER_TYPE) *out = g ? (GLint)g->type : 0;
    else *out = 0;
}

// The same in the game's own text: UberShader.fsh and the six effects made from it all read the picture with this line. A text without it stays as it is
static char *with_full_colours(const char *text) {
    static const char *const in[2] = { "precision mediump int;", "lColour = texture2D(diffuseTexture, v_texCoord);" };
    static const char *const more[2] = { "\nuniform mediump float fullColour;", " lColour.rgb = lColour.rgb * (1.0 - fullColour + fullColour * lColour.a);" };
    const char *a = strstr(text, in[0]), *b = a ? strstr(a, in[1]) : NULL;
    const size_t n = strlen(text) + strlen(more[0]) + strlen(more[1]) + 1;
    char *to = b ? malloc(n) : NULL;
    if (!to) return NULL;
    a += strlen(in[0]);
    b += strlen(in[1]);
    snprintf(to, n, "%.*s%s%.*s%s%s", (int)(a - text), text, more[0], (int)(b - a), a, more[1], b);
    return to;
}

// The program whose shaders come from the game's own text, and the attributes named for the program at hand
static struct { GLuint program; unsigned what; } g_own_text, g_ours;           // g_ours: made of the shaders above
static struct { GLuint program; int n; struct { GLuint index; char name[32]; } a[8]; } g_named;

static void attach_pair(GLuint program, const GameShader *v, const GameShader *f) {
    char s[120];
    const char *name = name_of(f->what, s, sizeof s);
    GLuint ov = 0, of = 0;
    if (v->known && f->known && v->what == f->what) { ov = vertex_for(f->what); of = fragment_for(f->what); }
    if (ov && of) {
        LOGI("gl", "the game draws with: %s", name);
        glAttachShader(program, ov);
        glAttachShader(program, of);
        g_ours.program = program;
        g_ours.what = f->what;
        return;
    }
    LOGI("gl", "the game draws with its own shader text: %s", name);
    g_own_text.program = program;
    g_own_text.what = f->what;
    const GameShader *both[] = { v, f };
    for (int i = 0; i < 2; i++) {
        GLuint id = glCreateShader(both[i]->type);
        char *full = gl_squeezes() && i == 1 && f->what & TEXTURE ? with_full_colours(f->text) : NULL;
        const GLchar *text = full ? full : both[i]->text;
        glShaderSource(id, 1, &text, NULL);
        free(full);
        glCompileShader(id);                                 // vitaGL waits with the work until the program is linked
        glAttachShader(program, id);
        glDeleteShader(id);                                  // when the program goes
    }
}

static void attach_shader(GLuint program, GLuint s) {
    static GLuint waiting;                                   // the program whose first shader is here
    static GameShader *first;
    GameShader *g = game_shader(s);
    if (!g || !g->text) return;
    if (waiting != program || !first->type || first->type == g->type) { waiting = program; first = g; return; }
    waiting = 0;
    if (g->type == GL_VERTEX_SHADER) attach_pair(program, g, first);
    else attach_pair(program, first, g);
}

static void delete_shader(GLuint s) {
    GameShader *g = game_shader(s);
    if (!g) return;
    free(g->text);
    *g = (GameShader){ 0 };
}

static void bind_attribute(GLuint p, GLuint index, const GLchar *name) {
    if (g_named.program != p) { g_named.program = p; g_named.n = 0; }
    if (g_named.n < 8) {
        g_named.a[g_named.n].index = index;
        snprintf(g_named.a[g_named.n++].name, sizeof g_named.a[0].name, "%s", name);
    }
    glBindAttribLocation(p, index, name);
}

static bool linked(GLuint p) {
    GLint ok = 0;
    uint64_t begun = work_begin();
    glLinkProgram(p);
    work_end(WORK_SHADERS, begun, 0);
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    return ok;
}

static void link_program(GLuint p) {
    bool ok = linked(p), own = g_own_text.program == p;
    if (!ok && own && g_own_text.what) {                     // (without any of the options it is no relative of ours)
        GLuint v = vertex_for(g_own_text.what), f = fragment_for(g_own_text.what);
        if (v && f) {
            glAttachShader(p, v);
            glAttachShader(p, f);
            for (int i = 0; g_named.program == p && i < g_named.n; i++) glBindAttribLocation(p, g_named.a[i].index, g_named.a[i].name);
            ok = linked(p);
            if (ok) LOGW("gl", "that text can't be made into a shader: the plain one is used");
        }
    }
    if (ok && g_ours.program == p && !(g_ours.what & SECOND_TEXTURE)) batch_program(p, g_ours.what & TEXTURE, g_ours.what & VERTEX_COLOUR);
    if (g_ours.program == p) g_ours.program = 0;
    if (own) g_own_text.program = 0;
    if (!ok) LOGE("gl", "program %u could not be made: what it draws stays away", p);    // see glUseProgram in vitaGL
}

const SymEntry g_shader_syms[] = {
    SYM_AS("glCreateShader", create_shader),
    SYM_AS("glShaderSource", shader_source),
    SYM_AS("glCompileShader", compile_shader),
    SYM_AS("glGetShaderiv", get_shader),
    SYM_AS("glAttachShader", attach_shader),
    SYM_AS("glDeleteShader", delete_shader),
    SYM_AS("glBindAttribLocation", bind_attribute),
    SYM_AS("glLinkProgram", link_program),
    SYM_END
};
