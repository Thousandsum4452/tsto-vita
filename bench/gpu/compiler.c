// The real vitaGL on the PC bench, part 3: the shader compiler (vitaShaRK over libshacccg.suprx). It makes no machine
// code; it reads from a shader's text which inputs, uniforms and textures it uses and what it does with them, as far as
// the shaders of this game go: src/gfx/shaders.c, and the game's own text as vitaGL translates it. That is enough for
// vitaGL (it asks for the parameters) and for draw.c (it does what the shader would do).
// It can't tell whether the real compiler accepts a text. NVIDIA's Cg compiler can, nearly: tools/check_shaders.py.
//   BENCH_SHADERS_FAIL=5     from the fifth on every shader comes back empty, as on the console in 0.2.4
//   BENCH_SHADERS_FAIL=5-6   only these two
//   BENCH_SHADERS_FAIL=ours  those of src/gfx/shaders.c, so that the game's own text has to do
#include "gpu.h"
#include "../objects.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <psp2/shacccg.h>
#include <vitashark.h>
#include "utils/shacccg_paramquery.h"             // of vitaGL

int bench_objects(void) __attribute__((weak));    // not in tests/test_graphics.c

typedef struct { char s[64]; } Token;
static Token g_tok[4096];
static int g_ntok;

static bool is(int i, const char *s) { return i >= 0 && i < g_ntok && !strcmp(g_tok[i].s, s); }

// Leaves the lines that #ifdef and #ifndef let through (all a shader of this game needs of a preprocessor)
static char *active_lines(const char *text) {
    static char names[64][64];
    int n = 0, depth = 0, off = 0;           // off: the depth at which lines began to be left out, 0: none are
    char *out = calloc(1, strlen(text) + 2), *o = out;
    for (const char *l = text; *l;) {
        size_t len = strcspn(l, "\n");
        const char *p = l + strspn(l, " \t");
        char word[64] = "", name[64] = "";
        if (*p == '#') {
            sscanf(p, "#%63s %63s", word, name);
            bool known = false;
            for (int i = 0; i < n; i++) known |= !strcmp(names[i], name);
            if (!strcmp(word, "ifdef") || !strcmp(word, "ifndef")) {
                depth++;
                if (!off && known != !strcmp(word, "ifdef")) off = depth;
            } else if (!strcmp(word, "else")) {
                if (off == depth) off = 0; else if (!off) off = depth;
            } else if (!strcmp(word, "endif")) {
                if (off == depth) off = 0;
                depth--;
            } else if (!strcmp(word, "define") && !off && n < 64) snprintf(names[n++], 64, "%s", name);
        } else if (!off) {
            memcpy(o, l, len);
            o += len;
            *o++ = '\n';
        }
        l += len + (l[len] == '\n');
    }
    return out;
}

static void tokenize(const char *p) {
    g_ntok = 0;
    while (*p && g_ntok < 4096) {
        if (isspace((unsigned char)*p)) { p++; continue; }
        size_t n = 1;
        if (isalnum((unsigned char)*p) || *p == '_') while (isalnum((unsigned char)p[n]) || p[n] == '_') n++;
        snprintf(g_tok[g_ntok++].s, 64, "%.*s", (int)(n < 63 ? n : 63), p);
        p += n;
    }
}

typedef struct { char type[32], name[64]; int semantic; bool in, out, used; } Decl;     // semantic: TEXCOORD number, -1 none, -2 another

static int components_of(const char *type) {
    if (!strcmp(type, "float4x4") || !strcmp(type, "mat4")) return 4;
    size_t n = strlen(type);
    return n && isdigit((unsigned char)type[n - 1]) ? type[n - 1] - '0' : 1;
}
static bool qualifier(int i) { return is(i, "lowp") || is(i, "mediump") || is(i, "highp") || is(i, "uniform") || is(i, "varying") || is(i, "vgl"); }

// Inside the functions: is the name used at all?
static bool used(const char *name, int body) {
    for (int i = body; i < g_ntok; i++) if (is(i, name)) return true;
    return false;
}

static struct { char name[64]; bool matrix; } g_params[32];        // what shark_get_internal_compile_output() lets vitaGL ask
static int g_nparams;
static void (*g_say)(const char *, shark_log_level, int);
static bool g_running;

static void add_param(Program *p, const Decl *d, int category, int resource) {
    Param *q = (Param *)params_of(p) + p->nparams;
    bool matrix = !strcmp(d->type, "float4x4") || !strcmp(d->type, "mat4");
    char *names = (char *)params_of(p) + 32 * sizeof(Param), *at = names;
    for (unsigned i = 0; i < p->nparams; i++) at = (char *)param_name(params_of(p) + i) + strlen(param_name(params_of(p) + i)) + 1;
    strcpy(at, d->name);
    q->name = (int32_t)(at - (char *)q);
    q->category = (uint16_t)category & 15;
    q->type = SCE_GXM_PARAMETER_TYPE_F32;
    q->components = (uint16_t)components_of(d->type) & 15;
    q->container = category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM ? 14 : 0;
    q->array_size = matrix ? 4 : 1;
    q->resource = resource;
    p->nparams++;
    snprintf(g_params[g_nparams].name, 64, "%s", d->name);
    g_params[g_nparams++].matrix = matrix;
}

static Program *understand(const char *source, bool vertex, uint32_t *size) {
    // vitaGL's translator puts a long header in front, which ends with its last #endif
    const char *text = source;
    if (strstr(source, "#define VITAGL")) for (const char *e = strstr(source, "#endif"); e; e = strstr(e + 6, "#endif")) text = e + 6;
    char *clean = active_lines(text);
    tokenize(clean);
    free(clean);

    Decl d[32];
    int nd = 0, body = g_ntok;
    for (int i = 0, depth = 0, start = 0; i < g_ntok; i++) {
        if (is(i, "{")) { if (body == g_ntok) body = i; depth++; }
        if (is(i, "}")) { depth--; if (!depth) start = i + 1; }
        if (depth || !is(i, ";")) continue;
        int k = start;
        start = i + 1;
        Decl x = { .semantic = -1 };
        if (is(k, "VIN") || is(k, "VOUT")) {                       // VIN(type name, number)
            x.in = is(k, "VIN");
            x.out = !x.in;
            x.semantic = atoi(g_tok[i - 2].s);
            k += 2;
        } else if (!is(k, "uniform") && !is(k, "varying") && !is(k, "vgl")) continue;
        while (qualifier(k)) k++;
        if (is(k, "in") || is(k, "out")) { x.in = is(k, "in"); x.out = !x.in; k++; }
        while (qualifier(k)) k++;
        snprintf(x.type, sizeof x.type, "%.31s", g_tok[k].s);
        snprintf(x.name, sizeof x.name, "%s", g_tok[k + 1].s);
        if (is(k + 2, ":")) x.semantic = strncmp(g_tok[k + 3].s, "TEXCOORD", 8) ? -2 : atoi(g_tok[k + 3].s + 8);
        if (nd < 32) d[nd++] = x;
    }

    Program *p = calloc(1, sizeof(Program) + 32 * sizeof(Param) + 1024);
    memcpy(p->magic, "GXP", 4);
    memcpy(p->ours, "TSTOFAKE", 8);
    p->params = (uint32_t)(sizeof(Program) - offsetof(Program, params));
    p->vertex = vertex;
    p->place = p->colour = p->texture = p->texture2 = -1;
    p->uniform = p->alpha_test = p->full = -1;
    *size = p->size = (uint32_t)(sizeof(Program) + 32 * sizeof(Param) + 1024);
    g_nparams = 0;
    int next_input = 0, next_uniform = 0, next_texture = 0;
    // The compiler leaves out what isn't used, so a parameter that is there matters
    for (int i = 0; i < nd; i++) {
        if (!used(d[i].name, body)) continue;
        if (d[i].out) continue;
        if (d[i].in && vertex) { add_param(p, &d[i], SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE, next_input); next_input += 4; }
        else if (d[i].in) {
            if (components_of(d[i].type) == 2) p->place = (int8_t)d[i].semantic; else p->colour = (int8_t)d[i].semantic;
        } else if (!strcmp(d[i].type, "sampler2D")) {
            if (!strcmp(d[i].name, "diffuseTexture")) p->texture = (int8_t)next_texture; else p->texture2 = (int8_t)next_texture;
            add_param(p, &d[i], SCE_GXM_PARAMETER_CATEGORY_SAMPLER, next_texture++);
        } else {
            bool matrix = components_of(d[i].type) == 4 && strchr(d[i].type, '4') && (strstr(d[i].type, "x4") || !strcmp(d[i].type, "mat4"));
            int need = matrix ? 16 : components_of(d[i].type);
            if (need >= 3) next_uniform = (next_uniform + 3) & ~3;
            if (!strcmp(d[i].name, "diffuseColour")) p->uniform = (int16_t)next_uniform;
            if (!strcmp(d[i].name, "fullColour")) p->full = (int16_t)next_uniform;
            if (!strcmp(d[i].name, "gAlphaTestVal")) p->alpha_test = (int16_t)next_uniform;
            if (matrix) p->matrix_first = next_uniform == 0;
            add_param(p, &d[i], SCE_GXM_PARAMETER_CATEGORY_UNIFORM, next_uniform);
            next_uniform += need;
        }
    }
    for (int i = body; i + 2 < g_ntok; i++) {
        if (vertex && is(i + 1, "=") && is(i + 3, ";"))              // output = input;
            for (int o = 0; o < nd; o++) {
                if (!d[o].out || d[o].semantic < 0 || !is(i, d[o].name)) continue;
                for (unsigned k = 0; k < p->nparams; k++)
                    if (is(i + 2, param_name(params_of(p) + k))) p->out[d[o].semantic] = (uint8_t)(1 + params_of(p)[k].resource);
            }
        if (vertex && is(i, "position") && is(i + 1, ".")) p->uses_position = true;
        if (!vertex && is(i + 1, ".") && is(i + 3, "=") && !(is(i + 4, g_tok[i].s) && is(i + 6, g_tok[i + 2].s)) && (is(i + 2, "xyz") || is(i + 2, "rgb"))) {
            if (is(i, "b") || is(i, "lBlendColour")) p->only_alpha2 = true; else p->only_alpha = true;
        }
    }
    if (vertex && (!p->uses_position || !p->matrix_first)) { free(p); return NULL; }     // no code, or not a shader of this game
    if (!vertex && body == g_ntok) { free(p); return NULL; }
    return p;
}

// ---- vitaShaRK's functions, as vitaGL calls them ------------------------------------------------------------------------------
int shark_init(const char *path) { (void)path; g_running = true; return 0; }
void shark_end(void) { g_running = false; }
void shark_set_allocators(void *(*m)(size_t), void (*f)(void *)) { (void)m; (void)f; }
void shark_install_log_cb(void (*cb)(const char *, shark_log_level, int)) { g_say = cb; }
void shark_set_warnings_level(shark_warn_level level) { (void)level; }
void shark_set_shader_association_path(const char *path) { (void)path; }

static Program *g_output;
bool g_gpu_fail_shaders;
SceGxmProgram *shark_compile_shader_extended(const char *src, uint32_t *size, shark_type type, shark_opt opt, int32_t fastmath, int32_t fastprecision, int32_t fastint) {
    (void)opt; (void)fastmath; (void)fastprecision; (void)fastint;
    static int first = -1, last;
    static bool ours;
    if (first < 0) {
        const char *e = getenv("BENCH_SHADERS_FAIL");
        first = last = 0;
        ours = e && !strcmp(e, "ours");
        if (e && sscanf(e, "%d-%d", &first, &last) == 1) last = 1 << 30;
    }
    if (!g_running) { gpu_problem("compiles a shader while the compiler isn't loaded"); return NULL; }
    if (strlen(src) != *size) gpu_problem("a shader of %u letters, but its size is given as %u", (unsigned)strlen(src), (unsigned)*size);
    int number = (int)++g_gpu.compiles;
    bool full = bench_objects && bench_objects() > OBJECTS_LIMIT;           // it needs locks of its own
    bool fail = full || g_gpu_fail_shaders || (first && number >= first && number <= last) || (ours && !strstr(src, "#define VITAGL"));
    if (!fail) g_output = understand(src, type == SHARK_VERTEX_SHADER, size);
    if (!g_output) {
        g_gpu.compiles_failed++;
        if (g_say) g_say(full ? "no kernel objects left" : fail ? "the bench was told to let this one fail" : "the bench can't read this shader", SHARK_LOG_ERROR, 1);
    }
    return (SceGxmProgram *)g_output;
}
void shark_clear_output(void) { free(g_output); g_output = NULL; }
const SceShaccCgCompileOutput *shark_get_internal_compile_output(void) { return (const SceShaccCgCompileOutput *)g_output; }

SceShaccCgParameter sceShaccCgGetFirstParameter(const SceShaccCgCompileOutput *o) { (void)o; return g_nparams ? &g_params[0] : NULL; }
SceShaccCgParameter sceShaccCgGetNextParameter(SceShaccCgParameter p) {
    int i = (int)(((const char *)p - (const char *)g_params) / (long)sizeof g_params[0]) + 1;
    return i < g_nparams ? &g_params[i] : NULL;
}
const char *sceShaccCgGetParameterName(SceShaccCgParameter p) { return p; }
SceShaccCgParameterClass sceShaccCgGetParameterClass(SceShaccCgParameter p) {
    bool matrix = g_params[((const char *)p - (const char *)g_params) / (long)sizeof g_params[0]].matrix;
    return matrix ? SCE_SHACCCG_PARAMETERCLASS_MATRIX : SCE_SHACCCG_PARAMETERCLASS_VECTOR;
}
const char *sceShaccCgGetParameterUserType(SceShaccCgParameter p) { (void)p; return NULL; }
SceUInt32 sceShaccCgGetParameterBufferIndex(SceShaccCgParameter p) { (void)p; return 0; }
