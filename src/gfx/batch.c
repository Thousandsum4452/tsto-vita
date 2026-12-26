// Many small drawings in one.
//
// The game draws every building, person, sign and piece of ground by itself: it sets where that is, and draws two triangles. In a full picture those
// are 550 calls, and each costs a Vita's processor 20 to 30 us however little there is to draw: a quarter of a frame. But nearly all of them use the same
// shader, and their pictures lie in a handful of pages (pages.c).
//
// So nothing is drawn at once here. The corners are put where they belong (what the graphics would have done with the matrix of the drawing), and
// wait together with others that use the same page. What comes later has to cover what came before, as in the game: a drawing may only
// join others from before when nothing that was drawn since then lies where it does. That is looked up on a coarse grid of the screen (`cells`).
// All that waits is drawn when the game changes something that counts for all (blending, a page's content, ...), when it draws in a way that
// can't be joined, and at the end of the frame.
//
// What lies outside the screen isn't drawn at all.
//
// And what was drawn can be drawn once more, by the same corners, moved and larger or smaller: batch_keep(), for frames in which only the map moves.
//
// The corners have to be read for that. The graphics have them in memory that the processor's cache leaves out, and its indices in video memory: slow to
// read there. So for small ones there is a copy (`copy_of`).
#include "batch.h"
#include "../android/bionic.h"
#include "../core/hand.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../loader/symbols.h"
#include <arm_neon.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

enum { ROOM = 49152, FRAMES = 4, CORNERS = 32768, INDICES = 65536, PARTS = 2048, BATCHES = 96, PROGRAMS = 32, ATTRIBUTES = 16, MOST_CORNERS = 1024, ROWS = 16, SWITCHES = 8 };
typedef struct { float x, y, z, u, v; uint32_t colour; } Corner;
typedef struct { GLuint buffer; GLint size; GLenum type; GLsizei stride; const uint8_t *at; } Attribute;
typedef struct {
    GLuint id;
    bool texture, vertex_colour, asked;
    GLint matrix, colour;                        // where the program has them. -1: it has none
    GLint place, uv, rgba;
    float m[16], c[4];                           // what the game set
    bool m_new, c_new;                           // and vitaGL doesn't know yet
} Program;
typedef struct { Program *p; GLuint texture; float colour[4]; uint32_t cells[ROWS]; int first, last; } Batch;
typedef struct { uint32_t at; uint16_t n; int16_t next; } Part;               // the indices of one drawing

typedef struct { GLenum from, to, what[SWITCHES]; bool on[SWITCHES]; } Blending;                      // how things blend, and what is on or off. 0: not known

static struct {                                  // what the game has set
    GLuint program, texture[2], array, elements;
    unsigned unit, enabled;
    Attribute a[ATTRIBUTES];
    Blending b;                                  // 0: it is set again, whatever it is
} g_game;
static Blending g_is = { .from = GL_ONE, .to = GL_ZERO };                    // how it really is
static Program g_program[PROGRAMS], *g_now;      // g_now: the game's, when it is one that can be joined
static Batch g_batch[BATCHES];
static int g_batches, g_parts, g_indices;
static Part g_part[PARTS];
static uint16_t *g_index;                        // first INDICES as they came, then room for one batch in order
static GLuint g_vao, g_buffer;
static Corner *g_corner;                         // the buffer: ROOM corners, used in a circle
static uint32_t g_used, g_begun[FRAMES], g_from; // corners since the start; where the last frames began, and what waits now
static unsigned g_frame;
static BatchCount g_count;
static unsigned g_told;
static bool g_off;

static struct {
    void (*use_program)(GLuint), (*uniform_matrix)(GLint, GLsizei, GLboolean, const GLfloat *), (*uniform4)(GLint, GLsizei, const GLfloat *);
    void (*bind_texture)(GLenum, GLuint), (*active_texture)(GLenum), (*bind_buffer)(GLenum, GLuint);
    void (*pointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *), (*enable_array)(GLuint), (*disable_array)(GLuint);
    void (*elements)(GLenum, GLsizei, GLenum, const void *), (*arrays)(GLenum, GLint, GLsizei);
    void (*buffer_data)(GLenum, GLsizei, const void *, GLenum), *(*map_buffer)(GLenum, GLenum);
    void (*delete_program)(GLuint), (*delete_textures)(GLsizei, const GLuint *), (*delete_buffers)(GLsizei, const GLuint *);
    void (*tex_image)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *);
    void (*tex_sub_image)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *);
    void (*enable)(GLenum), (*disable)(GLenum), (*blend_function)(GLenum, GLenum);
} g_next;

extern void *vglBufferPointer(GLuint buffer, int *size);  // (added to vitaGL, with the next)
extern void **vglBufferUser(GLuint buffer);
extern void *vglTextureRows(int *w, int *h, int *step);

// ---- a copy of what is in small buffers ----------------------------------------------------------------------------------------
// (made when a buffer is drawn from for the first time: most never are)
enum { MOST_COPIED = 8192, COPIES_KB = 3072, USUAL = 8, USUAL_SIZE = 12 };                    // USUAL: two triangles have the same six indices nearly everywhere
static uint8_t g_usual[USUAL][USUAL_SIZE];
static int g_usuals;
static uint32_t g_copied;                        // bytes
typedef struct { uint32_t size, a; uint8_t data[]; } Copy;
static void forget_copy(GLuint buffer) {
    void **p = vglBufferUser(buffer);
    if (!p || !*p) return;
    uint8_t *data = *p;
    *p = NULL;
    if (data >= g_usual[0] && data < g_usual[USUAL]) return;
    Copy *c = (Copy *)(void *)(data - offsetof(Copy, data));
    g_copied -= c->size;
    heap_give(c);
}
static void copy(GLuint buffer, const void *data, uint32_t n) {
    void **p = vglBufferUser(buffer);
    if (!p || !data || n > MOST_COPIED) return;
    if (n == USUAL_SIZE) {
        int i = 0;
        while (i < g_usuals && memcmp(g_usual[i], data, USUAL_SIZE)) i++;
        if (i == g_usuals && i < USUAL) memcpy(g_usual[g_usuals++], data, USUAL_SIZE);
        if (i < USUAL) { *p = g_usual[i]; return; }
    }
    if (g_copied > COPIES_KB << 10) return;
    Copy *c = heap_take(sizeof *c + n);
    if (!c) return;
    c->size = n;
    memcpy(c->data, data, n);
    g_copied += n;
    *p = c->data;
}
static const uint8_t *read_buffer(GLuint buffer) {
    void *const *p = vglBufferUser(buffer);
    if (p && *p) return *p;
    int size;
    const void *there = vglBufferPointer(buffer, &size);
    if (there && size > 0) copy(buffer, there, (uint32_t)size);
    return p && *p ? *p : there;
}

// ---- drawing what waits --------------------------------------------------------------------------------------------------------
static bool ready(void) {
    if (g_corner) return true;
    if (g_off) return false;
    g_index = malloc(2 * INDICES * sizeof *g_index);
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_buffer);
    if (g_index && g_vao && g_buffer) {
        glBindBuffer(GL_ARRAY_BUFFER, g_buffer);
        glBufferData(GL_ARRAY_BUFFER, ROOM * sizeof(Corner), NULL, GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, g_game.array);
        g_corner = vglBufferPointer(g_buffer, NULL);
    }
    g_off = !g_corner;
    if (g_off) LOGW("gl", "no memory to join drawings");
    return !g_off;
}
static void layout(const Program *p, uint32_t from) {                        // the corners are from there on
    const uint8_t *at = (const uint8_t *)(uintptr_t)(from % ROOM * sizeof(Corner));
    glVertexAttribPointer((GLuint)p->place, 3, GL_FLOAT, GL_FALSE, sizeof(Corner), at);
    glEnableVertexAttribArray((GLuint)p->place);
    if (p->texture) {
        glVertexAttribPointer((GLuint)p->uv, 2, GL_FLOAT, GL_FALSE, sizeof(Corner), at + offsetof(Corner, u));
        glEnableVertexAttribArray((GLuint)p->uv);
    }
    if (p->vertex_colour) {
        glVertexAttribPointer((GLuint)p->rgba, 4, GL_UNSIGNED_BYTE, GL_TRUE, sizeof(Corner), at + offsetof(Corner, colour));
        glEnableVertexAttribArray((GLuint)p->rgba);
    }
}
// ---- what is kept, to be shown again ----
enum { KEPT = 320 };
typedef struct { Program *p; GLuint texture; float colour[4]; uint32_t from; int at, n; uint8_t with; } Kept;
static struct {
    bool now, whole;                             // now: what is drawn is kept
    const char *why;                             // it isn't whole
    uint32_t begun;                              // its first corner
    int n, indices, withs;
    uint16_t *index;                             // INDICES
    Kept drawn[KEPT];
    Blending with[32];
} g_kept;
static void not_kept(const char *why) { if (g_kept.now && g_kept.whole) { g_kept.whole = false; g_kept.why = why; } }
static void forget_kept(void) { if (!g_kept.now) { g_kept.whole = false; g_kept.why = "a picture or a shader is gone"; } }
static void keep(const Batch *b, const uint16_t *order, int n) {
    if (!g_kept.whole) return;
    if (g_kept.n == KEPT || g_kept.indices + n > INDICES) { not_kept("too much"); return; }
    if (!g_kept.withs || memcmp(&g_kept.with[g_kept.withs - 1], &g_is, sizeof g_is)) {
        if (g_kept.withs == (int)(sizeof g_kept.with / sizeof *g_kept.with)) { not_kept("too many ways of blending"); return; }
        g_kept.with[g_kept.withs++] = g_is;
    }
    Kept *k = &g_kept.drawn[g_kept.n++];
    *k = (Kept){ .p = b->p, .texture = b->texture, .from = g_from, .at = g_kept.indices, .n = n, .with = (uint8_t)(g_kept.withs - 1) };
    memcpy(k->colour, b->colour, sizeof k->colour);
    memcpy(g_kept.index + g_kept.indices, order, (size_t)n * sizeof *order);
    g_kept.indices += n;
}

static void draw_all(void) {
    static const float as_it_is[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!g_batches) return;
    const uint64_t begun = work_begin();
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_buffer);
    if (g_game.unit) glActiveTexture(GL_TEXTURE0);
    GLuint program = g_game.program, texture = g_game.texture[0];
    const Program *with = NULL;
    const float *colour = NULL;
    uint16_t *order = g_index + INDICES;
    for (int i = 0; i < g_batches; i++) {
        const Batch *b = &g_batch[i];
        Program *p = b->p;
        if (p != with) {
            if (p->id != program) glUseProgram(program = p->id);
            layout(p, g_from);
            glUniformMatrix4fv(p->matrix, 1, GL_FALSE, as_it_is);
            p->m_new = true;
            with = p;
            colour = NULL;
        }
        if (p->colour != -1 && (!colour || memcmp(colour, b->colour, sizeof b->colour))) {
            glUniform4fv(p->colour, 1, b->colour);
            p->c_new = true;
            colour = b->colour;
        }
        if (p->texture && b->texture != texture) glBindTexture(GL_TEXTURE_2D, texture = b->texture);
        int n = 0;
        for (int k = b->first; k >= 0; k = g_part[k].next) {
            memcpy(order + n, g_index + g_part[k].at, g_part[k].n * sizeof *order);
            n += g_part[k].n;
        }
        glDrawElements(GL_TRIANGLES, n, GL_UNSIGNED_SHORT, order);
        g_count.calls++;
        if (g_kept.now) keep(b, order, n);
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, g_game.array);
    if (program != g_game.program) glUseProgram(g_game.program);
    if (texture != g_game.texture[0]) glBindTexture(GL_TEXTURE_2D, g_game.texture[0]);
    if (g_game.unit) glActiveTexture(GL_TEXTURE0 + g_game.unit);
    g_batches = g_parts = g_indices = 0;
    g_from = g_used;
    work_end(WORK_DRAWING, begun, 0);
}
static void blend_as(const Blending *b) {        // (what isn't in it was never touched)
    if (b->from != g_is.from || b->to != g_is.to) { g_next.blend_function(b->from, b->to); g_is.from = b->from; g_is.to = b->to; }
    for (int i = 0; i < SWITCHES && b->what[i]; i++)
        if (b->on[i] != g_is.on[i]) { (b->on[i] ? g_next.enable : g_next.disable)(b->what[i]); g_is.on[i] = b->on[i]; }
}
void batch_keep(bool on) {
    draw_all();
    g_kept.now = on;
    if (!on) return;
    if (!g_kept.index) g_kept.index = malloc(INDICES * sizeof *g_kept.index);
    g_kept.whole = g_kept.index != NULL;
    g_kept.why = g_kept.whole ? NULL : "no memory";
    g_kept.begun = g_used;
    g_kept.n = g_kept.indices = g_kept.withs = 0;
}
bool batch_is_kept(void) { return g_kept.whole && !g_kept.now; }
const char *batch_why_not_kept(void) { return g_kept.whole ? NULL : g_kept.why; }
void batch_show_again(const float to[16]) {
    draw_all();
    if (!batch_is_kept() || !g_kept.n) return;
    const uint64_t begun = work_begin();
    const Blending was = g_is;
    g_begun[g_frame % FRAMES] = g_kept.begun;    // (the graphics use its corners in this frame as well)
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_buffer);
    if (g_game.unit) glActiveTexture(GL_TEXTURE0);
    GLuint program = g_game.program, texture = g_game.texture[0];
    const Kept *before = NULL;
    for (int i = 0; i < g_kept.n; i++) {
        const Kept *k = &g_kept.drawn[i];
        Program *p = k->p;
        blend_as(&g_kept.with[k->with]);
        const bool another = !before || p != before->p;
        if (another && p->id != program) glUseProgram(program = p->id);
        if (another) { glUniformMatrix4fv(p->matrix, 1, GL_FALSE, to); p->m_new = true; }
        if (another || k->from != before->from) layout(p, k->from);
        if (p->colour != -1 && (another || memcmp(before->colour, k->colour, sizeof k->colour))) { glUniform4fv(p->colour, 1, k->colour); p->c_new = true; }
        if (p->texture && k->texture != texture) glBindTexture(GL_TEXTURE_2D, texture = k->texture);
        glDrawElements(GL_TRIANGLES, k->n, GL_UNSIGNED_SHORT, g_kept.index + k->at);
        g_count.calls++;
        before = k;
    }
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, g_game.array);
    if (program != g_game.program) glUseProgram(g_game.program);
    if (texture != g_game.texture[0]) glBindTexture(GL_TEXTURE_2D, g_game.texture[0]);
    if (g_game.unit) glActiveTexture(GL_TEXTURE0 + g_game.unit);
    blend_as(&was);
    work_end(WORK_DRAWING, begun, 0);
}
void batch_end_frame(void) {
    draw_all();
    g_begun[++g_frame % FRAMES] = g_used;
    g_game.b.from = g_game.b.to = 0;
    memset(g_game.b.what, 0, sizeof g_game.b.what);
    g_count.frames++;
    hand_wait();
}
BatchCount batch_count(void) {
    BatchCount c = g_count;
    c.copied_kb = g_copied >> 10;
    memset(&g_count, 0, sizeof g_count);
    return c;
}

// ---- one more ------------------------------------------------------------------------------------------------------------------
// Does the frame before the frame before ... still use that place? (The graphics are up to three frames behind.)
static bool has_room(uint32_t n) {
    if (g_from % ROOM + (g_used - g_from) + n > ROOM) {                       // from the start again (it may be full to the last place)
        draw_all();
        g_used += (ROOM - g_used % ROOM) % ROOM;
        g_from = g_used;
    }
    if (g_used - g_from + n > CORNERS) draw_all();
    return g_used + n - g_begun[(g_frame + 1) % FRAMES] <= ROOM;
}
static bool looks_right(Program *p) {
    if (!p->asked) {
        p->asked = true;
        p->matrix = glGetUniformLocation(p->id, "matWorldViewProj");
        p->colour = glGetUniformLocation(p->id, "diffuseColour");
        p->place = glGetAttribLocation(p->id, "position");
        p->uv = glGetAttribLocation(p->id, "uvs");
        p->rgba = glGetAttribLocation(p->id, "colourRGBA");
    }
    return p->matrix != -1 && p->place >= 0 && (!p->texture || p->uv >= 0) && (!p->vertex_colour || p->rgba >= 0);
}
// NULL: it can't be read here. bytes: so many are there, from what is returned on
static const uint8_t *data_of(GLint attribute, GLint size, GLenum type, uint32_t *bytes) {
    if (attribute < 0 || attribute >= ATTRIBUTES || !(g_game.enabled & 1u << attribute)) return NULL;
    const Attribute *a = &g_game.a[attribute];
    if (a->type != type || a->size < size || a->stride <= 0) return NULL;
    const uint8_t *base = a->buffer ? read_buffer(a->buffer) : NULL;
    if (!a->buffer) { *bytes = UINT32_MAX; return a->at; }
    int all = 0;
    vglBufferPointer(a->buffer, &all);
    if (!base || (uintptr_t)a->at >= (uintptr_t)all) return NULL;
    *bytes = (uint32_t)all - (uint32_t)(uintptr_t)a->at;
    return base + (uintptr_t)a->at;
}
static uint32_t across(float from, float to) {   // these columns of the grid
    const int a = from <= -1 ? 0 : (int)((from + 1) * 16), b = to >= 1 ? 31 : (int)((to + 1) * 16);
    return (b >= 31 ? 0xffffffffu : (1u << (b + 1)) - 1) & ~((1u << (a > 31 ? 31 : a)) - 1);
}
static Batch *batch_for(Program *p, uint32_t cells, int low, int high) {
    const GLuint texture = p->texture ? g_game.texture[0] : 0;
    for (int i = g_batches; i-- > 0;) {
        Batch *b = &g_batch[i];
        if (b->p == p && b->texture == texture && !memcmp(b->colour, p->c, sizeof p->c)) return b;
        uint32_t both = 0;
        for (int r = low; r <= high; r++) both |= b->cells[r];
        if (both & cells) break;
    }
    if (g_batches == BATCHES) return NULL;
    Batch *b = &g_batch[g_batches++];
    *b = (Batch){ .p = p, .texture = texture, .first = -1, .last = -1 };
    memcpy(b->colour, p->c, sizeof b->colour);
    return b;
}
// The corners of one drawing, where they are on the screen. least, greatest: of x and y
static float32x4_t where_is(const float32x4x4_t *by, float32x2_t xy, float32x2_t z) {
    return vmlaq_lane_f32(vmlaq_lane_f32(vmlaq_lane_f32(by->val[3], by->val[0], xy, 0), by->val[1], xy, 1), by->val[2], z, 0);
}
static void put_plain(Corner *to, const uint8_t *from, GLsizei step, uint32_t n, const float *m, float32x4_t *least, float32x4_t *greatest) {              // x y z u v
    const float32x4x4_t by = vld4q_f32(m);       // (the matrix comes row after row)
    const uint32x4_t first_three = { 0xffffffffu, 0xffffffffu, 0xffffffffu, 0 };
    float32x4_t low = vdupq_n_f32(INFINITY), high = vdupq_n_f32(-INFINITY);
    float32x2_t v_white = vreinterpret_f32_u32(vdup_n_u32(0xffffffffu));
    for (; n; n--, from += step, to++) {
        const float32x4_t xyzu = vld1q_f32((const float *)(const void *)from);
        const float32x4_t at = where_is(&by, vget_low_f32(xyzu), vget_high_f32(xyzu));
        low = vminq_f32(low, at);
        high = vmaxq_f32(high, at);
        v_white = vld1_lane_f32((const float *)(const void *)(from + 16), v_white, 0);
        vst1q_f32(&to->x, vbslq_f32(first_three, at, xyzu));
        vst1_f32(&to->v, v_white);
    }
    *least = low;
    *greatest = high;
}
static void put_any(Corner *to, const uint8_t *place, GLsizei step, const uint8_t *uv, GLsizei uv_step, const uint8_t *rgba, GLsizei rgba_step, uint32_t n, const float *m,
                    float32x4_t *least, float32x4_t *greatest) {
    const float32x4x4_t by = vld4q_f32(m);
    float32x4_t low = vdupq_n_f32(INFINITY), high = vdupq_n_f32(-INFINITY);
    for (; n; n--, place += step, uv += uv_step, rgba += rgba_step, to++) {
        const float32x4_t at = where_is(&by, vld1_f32((const float *)(const void *)place), vld1_dup_f32((const float *)(const void *)(place + 8)));
        low = vminq_f32(low, at);
        high = vmaxq_f32(high, at);
        const float32x2_t uvs = uv ? vld1_f32((const float *)(const void *)uv) : vdup_n_f32(0);
        const uint32x2_t colour = rgba ? vld1_dup_u32((const uint32_t *)(const void *)rgba) : vdup_n_u32(0xffffffffu);
        const float32x4_t rest = vcombine_f32(uvs, vreinterpret_f32_u32(colour));
        vst1q_f32(&to->x, vextq_f32(vextq_f32(at, at, 3), rest, 1));          // x y z u
        vst1_f32(&to->v, vget_low_f32(vextq_f32(rest, rest, 1)));
    }
    *least = low;
    *greatest = high;
}
static bool fits(uint32_t room, GLsizei step, uint32_t corner, uint32_t size) { return (uint64_t)corner * (uint32_t)step + size <= room; }
static bool join(GLenum mode, GLsizei n, GLenum type, const void *indices) {
    Program *p = g_now;
    if (!p || mode != GL_TRIANGLES || type != GL_UNSIGNED_SHORT || n <= 0 || n > INDICES / 4 || !looks_right(p) || !ready()) return false;
    const float *m = p->m;
    if (m[12] != 0 || m[13] != 0 || m[14] != 0 || m[15] != 1) return false;   // (row after row; nothing gets smaller with the distance)
    uint32_t room = 0, room_uv = UINT32_MAX, room_rgba = UINT32_MAX;
    const uint8_t *place = data_of(p->place, 3, GL_FLOAT, &room), *uv = p->texture ? data_of(p->uv, 2, GL_FLOAT, &room_uv) : NULL, *rgba = p->vertex_colour ? data_of(p->rgba, 4, GL_UNSIGNED_BYTE, &room_rgba) : NULL;
    const uint8_t *in_buffer = g_game.elements ? read_buffer(g_game.elements) : NULL;
    if (!place || (p->texture && !uv) || (p->vertex_colour && !rgba) || (g_game.elements && !in_buffer)) return false;
    const uint16_t *index = (const uint16_t *)(const void *)(in_buffer + (uintptr_t)indices);
    uint32_t most = 0, first_one = UINT16_MAX;
    for (GLsizei i = 0; i < n; i++) {
        if (index[i] > most) most = index[i];
        if (index[i] < first_one) first_one = index[i];
    }
    // A drawing whose corners aren't all in its buffer would take whatever lies behind it: a triangle over half the screen
    if (!fits(room, g_game.a[p->place].stride, most, 12) || (uv && !fits(room_uv, g_game.a[p->uv].stride, most, 8)) || (rgba && !fits(room_rgba, g_game.a[p->rgba].stride, most, 4))) {
        if (g_count.broken++ == 0 && g_told < 20) {
            g_told++;
            LOGW("gl", "a drawing wants corner %u of %d bytes from place %u on, its buffer has %u bytes more: left out", most, (int)g_game.a[p->place].stride, (unsigned)(uintptr_t)g_game.a[p->place].at, room);
        }
        return true;
    }
    // The shape of an animation has the corners of all its steps one after the other, and only those of one step are drawn
    const uint32_t corners = most - first_one + 1;
    if (corners > MOST_CORNERS) return false;
    if (g_parts == PARTS || g_indices + n > INDICES) draw_all();
    if (!has_room(corners)) { g_count.too_many++; return false; }

    Corner *to = &g_corner[g_used % ROOM];
    float32x4_t least, greatest;
    const GLsizei step = g_game.a[p->place].stride, uv_step = uv ? g_game.a[p->uv].stride : 0, rgba_step = rgba ? g_game.a[p->rgba].stride : 0;
    place += first_one * (uint32_t)step;
    if (uv) uv += first_one * (uint32_t)uv_step;
    if (rgba) rgba += first_one * (uint32_t)rgba_step;
    if (uv == place + 12 && !rgba && step == uv_step) put_plain(to, place, step, corners, m, &least, &greatest);
    else put_any(to, place, step, uv, uv_step, rgba, rgba_step, corners, m, &least, &greatest);
    const float left = vgetq_lane_f32(least, 0), right = vgetq_lane_f32(greatest, 0), below = vgetq_lane_f32(least, 1), above = vgetq_lane_f32(greatest, 1);
    const float edge = g_kept.now ? BATCH_EDGE : 1;
    if (!(left <= edge && right >= -edge && below <= edge && above >= -edge)) { g_count.left_out++; return true; }                // nobody sees it

    const uint32_t cells = across(left, right);
    const int low = below <= -1 ? 0 : (int)((below + 1) * (ROWS / 2)), high = above >= 1 ? ROWS - 1 : (int)((above + 1) * (ROWS / 2));
    const int first = low >= ROWS ? ROWS - 1 : low;
    Batch *b = batch_for(p, cells, first, high);
    if (!b) { draw_all(); b = batch_for(p, cells, first, high); }
    for (int r = first; r <= high; r++) b->cells[r] |= cells;
    const uint16_t base = (uint16_t)(g_used - g_from - first_one);
    uint16_t *order = g_index + g_indices;
    for (GLsizei i = 0; i < n; i++) order[i] = (uint16_t)(index[i] + base);
    g_part[g_parts] = (Part){ (uint32_t)g_indices, (uint16_t)n, -1 };
    if (b->last >= 0) g_part[b->last].next = (int16_t)g_parts;
    else b->first = g_parts;
    b->last = g_parts++;
    g_indices += n;
    g_used += corners;
    g_count.corners += corners;
    g_count.joined++;
    return true;
}
static void before_another(void) {               // something is drawn as the game says: what came before it, and what it has set
    draw_all();
    not_kept("something is drawn by itself");
    Program *p = g_now;
    if (!p) return;
    if (p->m_new) { g_next.uniform_matrix(p->matrix, 1, GL_FALSE, p->m); p->m_new = false; }
    if (p->c_new && p->colour != -1) { g_next.uniform4(p->colour, 1, p->c); p->c_new = false; }
}

// ---- the game's calls ----------------------------------------------------------------------------------------------------------
static void draw_elements(GLenum mode, GLsizei n, GLenum type, const void *indices) {
    g_count.drawings++;
    if (n == 0 || join(mode, n, type, indices)) return;
    before_another();
    g_next.elements(mode, n, type, indices);
}
static void draw_arrays(GLenum mode, GLint first, GLsizei n) {
    g_count.drawings++;
    before_another();
    g_next.arrays(mode, first, n);
}
static Program *find(GLuint id) {
    for (int i = 0; i < PROGRAMS; i++) if (id && g_program[i].id == id) return &g_program[i];
    return NULL;
}
static void use_program(GLuint id) {
    g_next.use_program(id);
    g_game.program = id;
    g_now = find(id);
    if (g_now && !looks_right(g_now)) g_now = NULL;
}
// (-1: the program doesn't have what the game wants to set. It asks and sets everything that any of its shaders has)
static void uniform_matrix(GLint where, GLsizei n, GLboolean turned, const GLfloat *m) {
    if (g_now && where == g_now->matrix && n == 1 && !turned) { memcpy(g_now->m, m, sizeof g_now->m); g_now->m_new = true; return; }
    if (where == -1) return;
    draw_all();
    not_kept("another matrix");
    g_next.uniform_matrix(where, n, turned, m);
}
static void uniform4(GLint where, GLsizei n, const GLfloat *v) {
    if (g_now && where == g_now->colour && n == 1) { memcpy(g_now->c, v, sizeof g_now->c); g_now->c_new = true; return; }
    if (where == -1) return;
    draw_all();
    not_kept("another colour");
    g_next.uniform4(where, n, v);
}
static void bind_texture(GLenum target, GLuint id) {
    g_next.bind_texture(target, id);
    if (g_game.unit < 2 && target == GL_TEXTURE_2D) g_game.texture[g_game.unit] = id;
}
static void active_texture(GLenum unit) { g_next.active_texture(unit); g_game.unit = unit - GL_TEXTURE0; }
static void bind_buffer(GLenum target, GLuint id) {
    g_next.bind_buffer(target, id);
    if (target == GL_ARRAY_BUFFER) g_game.array = id;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) g_game.elements = id;
}
static void buffer_data(GLenum target, GLsizei n, const void *data, GLenum usage) {
    const GLuint id = target == GL_ARRAY_BUFFER ? g_game.array : target == GL_ELEMENT_ARRAY_BUFFER ? g_game.elements : 0;
    void *const *p = vglBufferUser(id);
    const bool drawn = p && *p;
    forget_copy(id);
    g_next.buffer_data(target, n, data, usage);
    if (drawn && n > 0) copy(id, data, (uint32_t)n);
}
static void *map_buffer(GLenum target, GLenum access) {                       // the game writes into it by itself
    forget_copy(target == GL_ARRAY_BUFFER ? g_game.array : target == GL_ELEMENT_ARRAY_BUFFER ? g_game.elements : 0);
    return g_next.map_buffer(target, access);
}
static void pointer(GLuint i, GLint size, GLenum type, GLboolean whole, GLsizei stride, const void *at) {
    g_next.pointer(i, size, type, whole, stride, at);
    if (i < ATTRIBUTES) g_game.a[i] = (Attribute){ g_game.array, size, type, stride, at };
}
static void enable_array(GLuint i) { g_next.enable_array(i); if (i < ATTRIBUTES) g_game.enabled |= 1u << i; }
static void disable_array(GLuint i) { g_next.disable_array(i); if (i < ATTRIBUTES) g_game.enabled &= ~(1u << i); }
static void delete_program(GLuint id) {
    draw_all();
    not_kept("a shader is gone");
    forget_kept();
    Program *p = find(id);
    if (p) { if (p == g_now) g_now = NULL; *p = (Program){ 0 }; }
    g_next.delete_program(id);
}
static void delete_textures(GLsizei n, const GLuint *ids) {
    draw_all();
    hand_wait();
    for (int i = 0; i < g_kept.n; i++) for (GLsizei k = 0; k < n; k++) if (g_kept.drawn[i].texture == ids[k]) { not_kept("a picture is gone"); forget_kept(); i = g_kept.n; break; }
    g_next.delete_textures(n, ids);
}
static void delete_buffers(GLsizei n, const GLuint *ids) {
    for (GLsizei i = 0; i < n; i++) {
        if (!ids[i]) continue;
        forget_copy(ids[i]);
        if (g_game.array == ids[i]) g_game.array = 0;
        if (g_game.elements == ids[i]) g_game.elements = 0;
        for (int k = 0; k < ATTRIBUTES; k++) if (g_game.a[k].buffer == ids[i]) g_game.a[k] = (Attribute){ 0 };
    }
    g_next.delete_buffers(n, ids);
}
static void tex_image(GLenum target, GLint level, GLint kind, GLsizei w, GLsizei h, GLint edge, GLenum format, GLenum type, const void *data) {
    draw_all();
    not_kept("a picture comes");
    hand_wait();                                 // (vitaGL may give the old one back)
    g_next.tex_image(target, level, kind, w, h, edge, format, type, data);
}
// A picture for a page, copied by the other hand: the graphics only look at it when the frame is finished, and that waits for the hand (batch_end_frame)
extern void *sceClibMemcpy(void *to, const void *from, SceSize n);
static bool g_aside;
void batch_aside(bool on) { g_aside = on; }
typedef struct { uint8_t *to; const uint8_t *from; uint32_t line, step; int rows; } Rows;
static void copy_rows(const void *args) {
    const Rows *r = args;
    for (int i = 0; i < r->rows; i++) sceClibMemcpy(r->to + (uint32_t)i * r->step, r->from + (uint32_t)i * r->line, r->line);
}
static bool copy_aside(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    if (!g_aside || target != GL_TEXTURE_2D || level || format != GL_RGBA || type != GL_UNSIGNED_SHORT_4_4_4_4 || !data) return false;
    int all_w, all_h, step;
    uint8_t *at = vglTextureRows(&all_w, &all_h, &step);
    if (!at || x < 0 || y < 0 || w < 1 || h < 1 || x + w > all_w || y + h > all_h) return false;
    const Rows r = { at + y * step + x * 2, data, (uint32_t)w * 2, (uint32_t)step, h };
    hand_do(copy_rows, &r, sizeof r, r.line * (uint32_t)h);
    return true;
}
static void tex_sub_image(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    draw_all();
    not_kept("a picture comes");
    if (copy_aside(target, level, x, y, w, h, format, type, data)) return;
    hand_wait();                                 // (the hand may still have an older picture for the same place, and would come last)
    g_next.tex_sub_image(target, level, x, y, w, h, format, type, data);
}
// Blending is set before nearly every drawing, mostly to what it is already. (At the start of a frame nothing is taken for granted.)
static void blend_function(GLenum from, GLenum to) {
    if (g_game.b.from == from && g_game.b.to == to) return;
    draw_all();
    g_next.blend_function(from, to);
    g_is.from = g_game.b.from = from;
    g_is.to = g_game.b.to = to;
}
static void turn(GLenum what, bool on) {
    int i = 0;
    while (i < SWITCHES && g_game.b.what[i] != what && g_game.b.what[i]) i++;
    if (i < SWITCHES && g_game.b.what[i] == what && g_game.b.on[i] == on) return;
    draw_all();
    (on ? g_next.enable : g_next.disable)(what);
    if (i < SWITCHES) { g_game.b.what[i] = what; g_game.b.on[i] = on; }
    for (i = 0; i < SWITCHES && g_is.what[i] && g_is.what[i] != what;) i++;
    if (i < SWITCHES) { g_is.what[i] = what; g_is.on[i] = on; }
    else not_kept("too much is on or off");
}
static void enable(GLenum what) { turn(what, true); }
static void disable(GLenum what) { turn(what, false); }
// What counts for everything that is drawn after it
#define BEFORE(args, names, call) \
    static void (*g_next_##call)args; \
    static void before_##call args { draw_all(); not_kept(#call); g_next_##call names; }
#define UNIFORM(args, names, call) \
    static void (*g_next_##call)args; \
    static void before_##call args { if (where == -1) return; draw_all(); not_kept(#call); g_next_##call names; }
BEFORE((GLenum a), (a), glCullFace)
BEFORE((GLenum a), (a), glFrontFace)
BEFORE((GLbitfield a), (a), glClear)
BEFORE((GLuint a), (a), glLinkProgram)
UNIFORM((GLint where, GLint b), (where, b), glUniform1i)
UNIFORM((GLint where, uint32_t b), (where, b), glUniform1f)                         // (b: a float in an integer's register)
BEFORE((GLenum a, GLenum b, uint32_t c), (a, b, c), glTexParameterf)
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform1fv)
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform2fv)
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform3fv)
BEFORE((GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d), glViewport)
BEFORE((GLint a, GLint b, GLsizei c, GLsizei d), (a, b, c, d), glScissor)

void batch_program(unsigned id, bool texture, bool vertex_colour) {
    Program *p = find(id);
    for (int i = 0; i < PROGRAMS && !p; i++) if (!g_program[i].id) p = &g_program[i];
    if (!p) return;
    *p = (Program){ .id = id, .texture = texture, .vertex_colour = vertex_colour, .m = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
}

#define ENTRY(call, mine, next) { #call, (void *)mine, (void **)(void *)&next }
#define ENTRY_BEFORE(call) ENTRY(call, before_##call, g_next_##call)
void batch_install(void) {
    static const struct { const char *name; void *mine; void **next; } calls[] = {
        ENTRY(glUseProgram, use_program, g_next.use_program), ENTRY(glUniformMatrix4fv, uniform_matrix, g_next.uniform_matrix), ENTRY(glUniform4fv, uniform4, g_next.uniform4),
        ENTRY(glBindTexture, bind_texture, g_next.bind_texture), ENTRY(glActiveTexture, active_texture, g_next.active_texture), ENTRY(glBindBuffer, bind_buffer, g_next.bind_buffer),
        ENTRY(glBufferData, buffer_data, g_next.buffer_data), ENTRY(glMapBufferOES, map_buffer, g_next.map_buffer), ENTRY(glVertexAttribPointer, pointer, g_next.pointer), ENTRY(glEnableVertexAttribArray, enable_array, g_next.enable_array),
        ENTRY(glDisableVertexAttribArray, disable_array, g_next.disable_array), ENTRY(glDrawElements, draw_elements, g_next.elements), ENTRY(glDrawArrays, draw_arrays, g_next.arrays),
        ENTRY(glDeleteProgram, delete_program, g_next.delete_program), ENTRY(glDeleteTextures, delete_textures, g_next.delete_textures),
        ENTRY(glDeleteBuffers, delete_buffers, g_next.delete_buffers), ENTRY(glTexImage2D, tex_image, g_next.tex_image), ENTRY(glTexSubImage2D, tex_sub_image, g_next.tex_sub_image),
        ENTRY(glEnable, enable, g_next.enable), ENTRY(glDisable, disable, g_next.disable), ENTRY(glBlendFunc, blend_function, g_next.blend_function), ENTRY_BEFORE(glCullFace), ENTRY_BEFORE(glFrontFace), ENTRY_BEFORE(glClear), ENTRY_BEFORE(glLinkProgram),
        ENTRY_BEFORE(glUniform1i), ENTRY_BEFORE(glUniform1f), ENTRY_BEFORE(glTexParameterf), ENTRY_BEFORE(glUniform1fv), ENTRY_BEFORE(glUniform2fv), ENTRY_BEFORE(glUniform3fv),
        ENTRY_BEFORE(glViewport), ENTRY_BEFORE(glScissor) };
    enum { CALLS = sizeof calls / sizeof *calls };
    static SymEntry table[CALLS + 1];
    for (int i = 0; i < CALLS; i++) {
        *calls[i].next = sym_lookup(calls[i].name);
        if (!*calls[i].next) { LOGW("gl", "%s is missing: every drawing is done by itself", calls[i].name); return; }
        table[i] = (SymEntry){ calls[i].name, calls[i].mine };
    }
    sym_override_table(table);
}
