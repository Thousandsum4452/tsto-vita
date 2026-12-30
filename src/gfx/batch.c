// Many small drawings in one.
//
// The game draws every building, person, sign and piece of ground by itself: it sets where that is, and draws two triangles. In a full picture those
// are 550 calls, and each costs a Vita's processor 20 to 30 us however little there is to draw: a quarter of a frame. But nearly all of them use the same
// shader, and their pictures lie in a handful of pages (pages.c).
//
// So nothing is drawn at once here. The corners are put where they belong (what the graphics would have done with the matrix of the drawing), and
// wait together with others that use the same page. What comes later has to cover what came before, as in the game: a drawing may only
// join others from before when nothing that was drawn since then lies where it does. That is looked up on a coarse grid of the screen (`cells`), and only where that
// says maybe, drawing by drawing. (Up to 0.5.2 the grid alone decided. With money lying all over the town, the signs and the ground were in each other's cells: 96 groups, and full.)
// All that waits is drawn when the game changes something that counts for all (blending, a page's content, ...), when it draws in a way that
// can't be joined, and at the end of the frame.
//
// What lies outside the screen isn't drawn at all.
//
// And what was drawn can be drawn once more, by the same corners, moved and larger or smaller: batch_keep(), for frames in which only the map moves.
//
// The corners have to be read for that. The graphics have them in memory that the processor's cache leaves out, and its indices in video memory: slow to
// read there. So for small ones there is a copy (`copy_of`).
//
// And a whole frame can be written down instead of drawn (`List`), for a thread that shows it as often as the screen wants, while the game is at the next one (show.c).
// Then the game's calls hardly reach the graphics: what it sets is only remembered (g_game), and set for real when a call needs it (settle_...()). Something that can't be
// written down ends that: what there is so far is drawn, and the rest of that frame goes the usual way (go_direct).
#include "batch.h"
#include "gl_vita.h"
#include "squeeze.h"
#include "seen.h"
#include "../android/bionic.h"
#include "../core/hand.h"
#include "../core/log.h"
#include "../core/work.h"
#include "../loader/symbols.h"
#include <arm_neon.h>
#include <math.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <vitaGL.h>

enum { ROOM = 73728, FRAMES = 4, CORNERS = 32768, INDICES = 65536, PARTS = 2048, BATCHES = 96, PROGRAMS = 32, ATTRIBUTES = 16, MOST_CORNERS = 1024, ROWS = 16, SWITCHES = 8 };
typedef struct { float x, y, z, u, v; uint32_t colour; } Corner;
typedef struct { GLuint buffer; GLint size; GLenum type; GLsizei stride; const uint8_t *at; GLboolean whole; } Attribute;
typedef struct {
    GLuint id;
    bool texture, vertex_colour, asked;
    GLint matrix, colour;                        // where the program has them. -1: it has none
    GLint place, uv, rgba;
    GLint least;                                 // of the alpha test: where it is, and what the game set
    float a;
    bool a_known;
    GLint sampler;                               // set to the first picture already
    bool sampler_known;
    float m[16], c[4];                           // what the game set
    bool m_new, c_new;                           // and vitaGL doesn't know yet
} Program;
typedef struct { Program *p; GLuint texture; float colour[4], least; bool moves; uint32_t cells[ROWS]; int first, last; } Batch;
typedef struct { int16_t left, below, right, above; } Where;                   // on the screen, in 1/16000 of half its size, never smaller than it is
typedef struct { uint32_t at; uint16_t n; int16_t next; Where where; } Part;  // the indices of one drawing

typedef struct { GLenum from, to, what[SWITCHES]; bool on[SWITCHES]; } Blending;                      // how things blend, and what is on or off. 0: not known

static struct {                                  // what the game has set
    GLuint program, texture[2], array, elements;
    unsigned unit, enabled;
    Attribute a[ATTRIBUTES];
    Blending b;                                  // 0: it is set again, whatever it is
    GLenum cull, front;                          // 0: never set
    GLint view[4], cut[4];                       // as the game set them (glViewport, glScissor)
    float clear[4];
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
    void (*cull)(GLenum), (*front)(GLenum), (*clear)(GLbitfield), (*view)(GLint, GLint, GLsizei, GLsizei), (*cut)(GLint, GLint, GLsizei, GLsizei);
    void (*clear_colour)(uint32_t, uint32_t, uint32_t, uint32_t), (*uniform1f)(GLint, uint32_t), (*uniform1i)(GLint, GLint), (*parameter)(GLenum, GLenum, uint32_t);
    void (*get_integer)(GLenum, GLint *);
    GLboolean (*unmap_buffer)(GLenum);
} g_next;

extern void *vglBufferPointer(GLuint buffer, int *size);  // (added to vitaGL, with the next)
extern void **vglBufferUser(GLuint buffer);
extern void *vglTextureRows(int *w, int *h, int *step);
extern void *vglTextureBlocks(int *side);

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

// ---- colours in full ------------------------------------------------------------------------------------------------------------
// The shader has to know whether the picture is a squeezed one (shaders.c). Each program remembers what it was told last
enum { TOLD = 64 };
static struct { GLuint program; GLint at; int8_t is; } g_full[TOLD];           // is: -1: not told yet
static void forget_full(GLuint program) { if (g_full[program % TOLD].program == program) g_full[program % TOLD].program = 0; }
static void tell_full(GLuint program, GLuint texture) {                       // (it is the one in use)
    if (!gl_squeezes() || !program) return;
    __typeof__(*g_full) *f = &g_full[program % TOLD];
    if (f->program != program) { f->program = program; f->at = glGetUniformLocation(program, "fullColour"); f->is = -1; }
    const bool is = gl_is_squeezed(texture);
    if (f->at == -1 || f->is == is) return;
    glUniform1f(f->at, is);
    f->is = is;
}
// ---- a frame that is written down ----------------------------------------------------------------------------------------------
enum { OPS = 1200, LOOKS = 128, GONE = 256, WAYS = 4096 };
typedef struct { Blending b; GLenum cull, front; GLint view[4], cut[4]; } Look;                      // view, cut: in the screen's own pixels
typedef struct { Program *p; GLuint texture; float colour[4], least; uint32_t from; int at, n; uint8_t with; bool moves; } Op;        // n < 0: everything is cleared (at: what). moves: with the map
typedef struct { Op op[OPS]; Look with[LOOKS]; uint16_t *index; int ops, withs, indices; uint32_t begun; float at[16]; bool has_town; } List;
static struct {
    bool split;                                  // there is a thread that shows frames
    bool on;                                     // this frame is written down
    bool held;                                   // it isn't any more, and the graphics are the game's until it is over
    bool town;                                   // what is drawn now is the town
    bool ready;                                  // `shows` can be shown
    int writes, shows;
    const char *why;                             // the last one could not be written down to its end
    Look look;                                   // that counts now
    float before[16], moved[16];                 // from where the town was looked at in the frame before; what brings a place of that to where it is now
    bool had_town, knows_moved;
    GLuint gone[2][GONE];                        // pictures the game has given back: in the frame before, in this one
    int gone_n[2];
} g_w = { .shows = 1 };
static List *g_list;                             // two
// What the graphics really have of what the game set. NOBODY_KNOWS after the other thread was at it
#define NOBODY_KNOWS 0xffffffffu
static struct { GLuint program, texture[2], array, elements; unsigned unit; } g_real;
static void nobody_knows(void) { g_real.program = g_real.texture[0] = g_real.texture[1] = g_real.array = g_real.elements = g_real.unit = NOBODY_KNOWS; }

// Whoever calls the graphics has this lock, once there are two who do
static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
void batch_lock(void) { pthread_mutex_lock(&g_lock); }
void batch_unlock(void) { pthread_mutex_unlock(&g_lock); }
static void lock(void) { if (g_w.split && !g_w.held) pthread_mutex_lock(&g_lock); }                   // (the game's thread)
static void unlock(void) { if (g_w.split && !g_w.held) pthread_mutex_unlock(&g_lock); }

static void settle_texture(void) {               // (all of these: under the lock)
    if (!g_w.on) return;
    const unsigned unit = g_game.unit < 2 ? g_game.unit : 0;
    if (g_real.unit != g_game.unit) g_next.active_texture(GL_TEXTURE0 + (g_real.unit = g_game.unit));
    if (g_real.texture[unit] != g_game.texture[unit]) g_next.bind_texture(GL_TEXTURE_2D, g_real.texture[unit] = g_game.texture[unit]);
}
static void settle_buffer(GLenum target) {
    if (!g_w.on) return;
    if (target == GL_ARRAY_BUFFER && g_real.array != g_game.array) g_next.bind_buffer(target, g_real.array = g_game.array);
    if (target == GL_ELEMENT_ARRAY_BUFFER && g_real.elements != g_game.elements) g_next.bind_buffer(target, g_real.elements = g_game.elements);
}
static void settle_program(void) { if (g_w.on && g_real.program != g_game.program) g_next.use_program(g_real.program = g_game.program); }
static uint32_t bits(float f) { uint32_t b; memcpy(&b, &f, sizeof b); return b; }

// ---- drawing what waits --------------------------------------------------------------------------------------------------------
static bool ready(void) {
    if (g_corner) return true;
    if (g_off) return false;
    g_index = malloc(2 * INDICES * sizeof *g_index);
    lock();
    glGenVertexArrays(1, &g_vao);
    glGenBuffers(1, &g_buffer);
    if (g_index && g_vao && g_buffer) {
        glBindBuffer(GL_ARRAY_BUFFER, g_buffer);
        glBufferData(GL_ARRAY_BUFFER, ROOM * sizeof(Corner), NULL, GL_STREAM_DRAW);
        glBindBuffer(GL_ARRAY_BUFFER, g_real.array = g_game.array);
        g_corner = vglBufferPointer(g_buffer, NULL);
    }
    unlock();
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

// ---- what goes with the map ----
// The signs over the buildings (money, a job that is done) are drawn after the town, among the buttons, and the game puts each where its building is on the screen. When the
// map is shown from somewhere in between, they have to go with it, and the buttons mustn't. Nothing says which is which. But whatever went exactly as far as the map did since
// the frame before is on the map, and what stayed where it was is not.
typedef struct { uint32_t key; float x, y; bool moves; uint32_t frame; } Way;
static Way g_way[2][WAYS];
static uint32_t g_way_frame[2] = { 0, 1 };       // whoever has another number is an old one
static int g_ways;                               // this frame's
static void ways_forget(void) {                  // the next frame's take the place of the ones before these
    g_ways ^= 1;
    g_way_frame[g_ways] += 2;
}
static bool goes_with_map(uint32_t key, float x, float y) {
    enum { TRIES = 12 };
    if (!g_list[g_w.writes].has_town) return false;
    const float px = 2 / 960.0f, py = 2 / 544.0f, near = 1.6f, *m = g_w.moved;
    const uint32_t from = (key * 2654435761u >> 16) % WAYS;
    bool moves = false;
    for (uint32_t i = 0; g_w.knows_moved && i < TRIES; i++) {
        const Way *w = &g_way[!g_ways][(from + i) % WAYS];
        if (w->frame != g_way_frame[!g_ways]) break;
        if (w->key != key) continue;
        const float to_x = m[0] * w->x + m[3], to_y = m[5] * w->y + m[7];
        const bool here = fabsf(x - w->x) < 0.6f * px && fabsf(y - w->y) < 0.6f * py;
        const bool there = fabsf(x - to_x) < near * px && fabsf(y - to_y) < near * py;
        const bool far = fabsf(to_x - w->x) > 2 * px || fabsf(to_y - w->y) > 2 * py;      // the map went far enough to tell
        if (far ? here : there && !w->moves) { moves = false; break; }
        if (there) { moves = far || w->moves; break; }
    }
    for (uint32_t i = 0; i < TRIES; i++) {
        Way *w = &g_way[g_ways][(from + i) % WAYS];
        if (w->frame == g_way_frame[g_ways]) continue;
        *w = (Way){ key, x, y, moves, g_way_frame[g_ways] };
        break;
    }
    return moves;
}
void batch_seen_from(const float at[16]) {
    if (!g_w.on) return;
    List *l = &g_list[g_w.writes];
    if (!seen_is_flat(at)) return;
    memcpy(l->at, at, sizeof l->at);
    l->has_town = true;
    g_w.knows_moved = g_w.had_town && seen_from_old_to_new(g_w.moved, at, g_w.before) && seen_only_moved(g_w.moved);
}

// All that waits goes into the list. false: there is no room for it
static bool write_all(void) {
    List *l = &g_list[g_w.writes];
    g_w.look.b = g_is;
    if (l->ops + g_batches > OPS || l->indices + g_indices > INDICES) return false;
    int with = l->withs - 1;
    while (with >= 0 && memcmp(&l->with[with], &g_w.look, sizeof g_w.look)) with--;
    if (with < 0) {
        if (l->withs == LOOKS) return false;
        l->with[with = l->withs++] = g_w.look;
    }
    for (int i = 0; i < g_batches; i++) {
        const Batch *b = &g_batch[i];
        Op *o = &l->op[l->ops++];
        *o = (Op){ .p = b->p, .texture = b->texture, .least = b->least, .from = g_from, .at = l->indices, .with = (uint8_t)with, .moves = b->moves };
        memcpy(o->colour, b->colour, sizeof o->colour);
        for (int k = b->first; k >= 0; k = g_part[k].next) {
            memcpy(l->index + l->indices, g_index + g_part[k].at, g_part[k].n * sizeof *l->index);
            l->indices += g_part[k].n;
        }
        o->n = l->indices - o->at;
    }
    g_batches = g_parts = g_indices = 0;
    g_from = g_used;
    return true;
}
static void go_direct(const char *why);   // (below)
static void draw_all(void) {
    static const float as_it_is[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
    if (!g_batches) return;
    if (g_w.on) {
        if (write_all()) return;
        go_direct("too much of it");
    }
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
        if (p->texture) tell_full(p->id, texture);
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
    g_w.town = on;
    if (g_w.on || g_w.held) { g_kept.now = g_kept.whole = false; g_kept.why = "it was written down"; return; }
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
        if (p->texture) tell_full(p->id, texture);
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
// ---- showing what was written down ----
static void look_as(const Look *l, const Look *before) {
#define OTHER(what) (!before || memcmp(&l->what, &before->what, sizeof l->what))
    if (l->b.from && OTHER(b)) {
        g_next.blend_function(l->b.from, l->b.to);
        for (int i = 0; i < SWITCHES && l->b.what[i]; i++) (l->b.on[i] ? g_next.enable : g_next.disable)(l->b.what[i]);
    }
    if (l->cull && OTHER(cull)) g_next.cull(l->cull);
    if (l->front && OTHER(front)) g_next.front(l->front);
    if (l->view[2] && OTHER(view)) glViewport(l->view[0], l->view[1], l->view[2], l->view[3]);
    if (l->cut[2] && OTHER(cut)) glScissor(l->cut[0], l->cut[1], l->cut[2], l->cut[3]);
#undef OTHER
}
static void draw_list(const List *l, const float to[16]) {
    glBindVertexArray(g_vao);
    glBindBuffer(GL_ARRAY_BUFFER, g_buffer);
    glActiveTexture(GL_TEXTURE0);
    const Op *before = NULL;                     // what was drawn last
    const Look *look = NULL;
    for (int i = 0; i < l->ops; i++) {
        const Op *o = &l->op[i];
        if (look != &l->with[o->with]) { look_as(&l->with[o->with], look); look = &l->with[o->with]; }
        if (o->n < 0) { glClearColor(o->colour[0], o->colour[1], o->colour[2], o->colour[3]); g_next.clear((GLbitfield)o->at); continue; }
        Program *p = o->p;
        const bool another = !before || p != before->p;
        if (another) glUseProgram(p->id);
        if (another || o->moves != before->moves) glUniformMatrix4fv(p->matrix, 1, GL_FALSE, o->moves ? to : SEEN_AS_IT_IS);
        if (another || o->from != before->from) layout(p, o->from);
        if (p->colour != -1 && (another || memcmp(before->colour, o->colour, sizeof o->colour))) glUniform4fv(p->colour, 1, o->colour);
        if (p->least != -1 && p->a_known && (another || before->least != o->least)) glUniform1f(p->least, o->least);
        if (p->texture && (!before || !before->p->texture || o->texture != before->texture)) glBindTexture(GL_TEXTURE_2D, o->texture);
        if (p->texture) tell_full(p->id, o->texture);
        glDrawElements(GL_TRIANGLES, o->n, GL_UNSIGNED_SHORT, l->index + o->at);
        g_count.calls++;
        before = o;
    }
    glBindVertexArray(0);
    nobody_knows();
}
// The rest of this frame goes the usual way. What the game has set is set for real, all of it: the graphics may have anything
static void go_direct(const char *why) {
    if (!g_w.on) return;
    lock();
    g_w.held = true;                             // (until batch_end_direct)
    g_w.why = why;
    g_w.ready = false;
    draw_list(&g_list[g_w.writes], SEEN_AS_IT_IS);
    settle_texture();
    for (unsigned unit = 0; unit < 2; unit++) {
        g_next.active_texture(GL_TEXTURE0 + unit);
        g_next.bind_texture(GL_TEXTURE_2D, g_game.texture[unit]);
    }
    g_next.active_texture(GL_TEXTURE0 + g_game.unit);
    for (GLuint i = 0; i < ATTRIBUTES; i++) {
        const Attribute *a = &g_game.a[i];
        if (a->size) { g_next.bind_buffer(GL_ARRAY_BUFFER, a->buffer); g_next.pointer(i, a->size, a->type, a->whole, a->stride, a->at); }
        if (g_game.enabled & 1u << i) g_next.enable_array(i); else g_next.disable_array(i);
    }
    g_next.bind_buffer(GL_ARRAY_BUFFER, g_game.array);
    g_next.bind_buffer(GL_ELEMENT_ARRAY_BUFFER, g_game.elements);
    for (int i = 0; i < PROGRAMS; i++) {
        Program *p = &g_program[i];
        if (!p->id || !p->asked) continue;
        p->m_new = p->c_new = true;
        if (p->least != -1 && p->a_known) { g_next.use_program(p->id); g_next.uniform1f(p->least, bits(p->a)); }
    }
    g_next.use_program(g_game.program);
    g_w.look.b = g_is;
    look_as(&g_w.look, NULL);
    g_next.clear_colour(bits(g_game.clear[0]), bits(g_game.clear[1]), bits(g_game.clear[2]), bits(g_game.clear[3]));
    g_w.on = false;
}
static void really_gone(int which) {             // (under the lock)
    if (g_w.gone_n[which]) g_next.delete_textures(g_w.gone_n[which], g_w.gone[which]);
    g_w.gone_n[which] = 0;
}
static void next_frame(void) {                   // nothing is taken for granted
    g_game.b.from = g_game.b.to = 0;
    memset(g_game.b.what, 0, sizeof g_game.b.what);
    g_count.frames++;
}
static void read_look(void) {                    // (the game's numbers for these two are others when its picture is drawn larger: gl_vita.c)
    glGetIntegerv(GL_VIEWPORT, g_w.look.view);
    glGetIntegerv(GL_SCISSOR_BOX, g_w.look.cut);
}
bool batch_split(bool on) {
    if (on && !g_list) {
        g_list = calloc(2, sizeof *g_list);
        uint16_t *index = malloc(2 * INDICES * sizeof *index);
        if (!g_list || !index || !ready()) { free(g_list); free(index); g_list = NULL; return false; }
        g_list[0].index = index;
        g_list[1].index = index + INDICES;
    }
    if (on == g_w.split) return true;
    if (!on) {
        pthread_mutex_lock(&g_lock);             // (the other thread is done with the last one)
        g_w.ready = false;
        really_gone(0);
        really_gone(1);
        pthread_mutex_unlock(&g_lock);
    }
    g_w.split = on;
    g_w.had_town = false;
    return true;
}
bool batch_write(void) {
    if (!g_w.split || g_w.on || g_w.held || !g_corner) return false;
    draw_all();
    lock();
    // (what the usual way left in the graphics is what the game has set, except for what it has and these don't know: so all is asked or set again)
    if (!g_w.ready) read_look();
    nobody_knows();
    unlock();
    g_w.look.cull = g_game.cull;
    g_w.look.front = g_game.front;
    List *l = &g_list[g_w.writes];
    l->ops = l->withs = l->indices = 0;
    l->has_town = false;
    l->begun = g_used;
    g_w.on = true;
    g_w.town = g_w.knows_moved = false;
    g_w.why = NULL;
    return true;
}
bool batch_is_written(void) { return g_w.on; }
const char *batch_why_not_written(void) { return g_w.why; }
void batch_draw_directly(const char *why) { draw_all(); go_direct(why); }
bool batch_written(void) {
    draw_all();
    if (!g_w.on) return false;
    hand_wait();
    pthread_mutex_lock(&g_lock);
    return true;
}
static void hand_over(bool keep) {
    g_w.shows = g_w.writes;
    g_w.writes ^= 1;
    g_w.ready = true;
    g_w.on = false;
    const List *l = &g_list[g_w.shows];
    if (l->has_town) memcpy(g_w.before, l->at, sizeof g_w.before);
    g_w.had_town = l->has_town;
    really_gone(0);                              // (the list before this one had them; those of this frame may be in this one)
    memcpy(g_w.gone[0], g_w.gone[1], (size_t)g_w.gone_n[1] * sizeof **g_w.gone);
    g_w.gone_n[0] = g_w.gone_n[1];
    g_w.gone_n[1] = 0;
    if (!keep) pthread_mutex_unlock(&g_lock);
    next_frame();
    ways_forget();
}
void batch_hand_over(void) { hand_over(false); }
void batch_hand_over_kept(void) { hand_over(true); }
void batch_end_direct(void) {
    if (!g_w.held) return;
    really_gone(0);
    really_gone(1);
    g_w.had_town = false;
    g_w.held = false;
    pthread_mutex_unlock(&g_lock);
}
bool batch_town_at(float at[16]) {
    if (!g_w.ready || !g_list[g_w.shows].has_town) return false;
    memcpy(at, g_list[g_w.shows].at, 16 * sizeof *at);
    return true;
}
bool batch_show(const float to[16]) {
    if (!g_w.ready) return false;
    const List *l = &g_list[g_w.shows];
    g_begun[++g_frame % FRAMES] = l->begun;
    draw_list(l, to);
    return true;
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
    if (g_w.split) {                             // frames are shown again and again: none of the last ones, nor the one that is written down now
        uint32_t most = g_w.on ? g_used - g_list[g_w.writes].begun : 0;
        if (g_w.ready && g_used - g_list[g_w.shows].begun > most) most = g_used - g_list[g_w.shows].begun;
        for (int i = 0; i < FRAMES; i++) { const uint32_t since = g_used - __atomic_load_n(&g_begun[i], __ATOMIC_RELAXED); if (since > most) most = since; }
        return most + n <= ROOM;
    }
    return g_used + n - g_begun[(g_frame + 1) % FRAMES] <= ROOM;
}
static bool looks_right(Program *p) {
    if (!p->asked) {
        p->asked = true;
        lock();
        p->least = glGetUniformLocation(p->id, "gAlphaTestVal");
        p->matrix = glGetUniformLocation(p->id, "matWorldViewProj");
        p->colour = glGetUniformLocation(p->id, "diffuseColour");
        p->place = glGetAttribLocation(p->id, "position");
        p->uv = glGetAttribLocation(p->id, "uvs");
        p->rgba = glGetAttribLocation(p->id, "colourRGBA");
        unlock();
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
static Where where_on_screen(float left, float below, float right, float above) {
    const float32x4_t all = { left, below, -right, -above }, most = vdupq_n_f32(32000);
    const float32x4_t v = vmaxq_f32(vminq_f32(vmulq_n_f32(all, 16000), most), vnegq_f32(most));
    const int32x4_t n = vsubq_s32(vcvtq_s32_f32(v), vdupq_n_s32(1));          // (a little too far out on every side)
    return (Where){ (int16_t)vgetq_lane_s32(n, 0), (int16_t)vgetq_lane_s32(n, 1), (int16_t)-vgetq_lane_s32(n, 2), (int16_t)-vgetq_lane_s32(n, 3) };
}
static bool lies_there(const Batch *b, const Where *w) {
    for (int k = b->first; k >= 0; k = g_part[k].next) {
        const Where *o = &g_part[k].where;
        if (o->left < w->right && w->left < o->right && o->below < w->above && w->below < o->above) return true;
    }
    return false;
}
static Batch *batch_for(Program *p, uint32_t cells, int low, int high, const Where *where, bool moves) {
    const GLuint texture = p->texture ? g_game.texture[0] : 0;
    for (int i = g_batches; i-- > 0;) {
        Batch *b = &g_batch[i];
        if (b->p == p && b->texture == texture && b->moves == moves && !memcmp(b->colour, p->c, sizeof p->c)) return b;
        uint32_t both = 0;
        for (int r = low; r <= high; r++) both |= b->cells[r];
        if ((both & cells) && lies_there(b, where)) break;
    }
    if (g_batches == BATCHES) return NULL;
    Batch *b = &g_batch[g_batches++];
    *b = (Batch){ .p = p, .texture = texture, .least = p->a, .moves = moves, .first = -1, .last = -1 };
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
    if (corners > (g_w.on ? 16 * MOST_CORNERS : MOST_CORNERS)) return false;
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
    const bool moves = g_w.on && (g_w.town || goes_with_map((uint32_t)(uintptr_t)g_game.a[p->place].at ^ g_game.a[p->place].buffer * 0x9e3779b1u, m[3], m[7]));
    const float edge = g_kept.now || (g_w.on && moves) ? BATCH_EDGE : 1;
    if (!(left <= edge && right >= -edge && below <= edge && above >= -edge)) { g_count.left_out++; return true; }                // nobody sees it

    const uint32_t cells = across(left, right);
    const int low = below <= -1 ? 0 : (int)((below + 1) * (ROWS / 2)), high = above >= 1 ? ROWS - 1 : (int)((above + 1) * (ROWS / 2));
    const int first = low >= ROWS ? ROWS - 1 : low;
    const Where where = where_on_screen(left, below, right, above);
    Batch *b = batch_for(p, cells, first, high, &where, moves);
    if (!b) { draw_all(); b = batch_for(p, cells, first, high, &where, moves); }
    for (int r = first; r <= high; r++) b->cells[r] |= cells;
    const uint16_t base = (uint16_t)(g_used - g_from - first_one);
    uint16_t *order = g_index + g_indices;
    for (GLsizei i = 0; i < n; i++) order[i] = (uint16_t)(index[i] + base);
    g_part[g_parts] = (Part){ (uint32_t)g_indices, (uint16_t)n, -1, where };
    if (b->last >= 0) g_part[b->last].next = (int16_t)g_parts;
    else b->first = g_parts;
    b->last = g_parts++;
    g_indices += n;
    g_used += corners;
    g_count.corners += corners;
    g_count.joined++;
    return true;
}
// In a frame that is written down: what isn't three corners at a time is made so
static bool join_as_triangles(GLenum mode, GLint first, GLsizei n, GLenum type, const void *indices) {
    static uint16_t order[3 * 4096];
    if (n < 3 || n > 4096 || (mode != GL_TRIANGLES && mode != GL_TRIANGLE_STRIP && mode != GL_TRIANGLE_FAN)) return false;
    const uint16_t *from = NULL;
    if (type) {
        const uint8_t *in_buffer = g_game.elements ? read_buffer(g_game.elements) : NULL;
        if (type != GL_UNSIGNED_SHORT || (g_game.elements && !in_buffer)) return false;
        from = (const uint16_t *)(const void *)(in_buffer + (uintptr_t)indices);
    } else if (first < 0 || first + n > UINT16_MAX) return false;
#define CORNER(i) (from ? from[i] : (uint16_t)(first + (i)))
    int k = 0;
    if (mode == GL_TRIANGLES) for (int i = 0; i < n - n % 3; i++) order[k++] = CORNER(i);
    else for (int i = 0; i + 2 < n; i++) {
        order[k++] = mode == GL_TRIANGLE_FAN ? CORNER(0) : CORNER(i + (i & 1));     // (every second one of a strip goes round the other way)
        order[k++] = mode == GL_TRIANGLE_FAN ? CORNER(i + 1) : CORNER(i + 1 - (i & 1));
        order[k++] = CORNER(i + 2);
    }
#undef CORNER
    const GLuint elements = g_game.elements;
    g_game.elements = 0;
    const bool joined = join(GL_TRIANGLES, k, GL_UNSIGNED_SHORT, order);
    g_game.elements = elements;
    return joined;
}
static void before_another(void) {               // something is drawn as the game says: what came before it, and what it has set
    draw_all();
    go_direct(!g_now ? "a shader of the game's own" : "a drawing of another kind");
    not_kept("something is drawn by itself");
    tell_full(g_game.program, g_game.texture[0]);
    Program *p = g_now;
    if (!p) return;
    if (p->m_new) { g_next.uniform_matrix(p->matrix, 1, GL_FALSE, p->m); p->m_new = false; }
    if (p->c_new && p->colour != -1) { g_next.uniform4(p->colour, 1, p->c); p->c_new = false; }
}

// ---- the game's calls ----------------------------------------------------------------------------------------------------------
static void draw_elements(GLenum mode, GLsizei n, GLenum type, const void *indices) {
    g_count.drawings++;
    if (n == 0 || join(mode, n, type, indices) || (g_w.on && mode != GL_TRIANGLES && join_as_triangles(mode, 0, n, type, indices))) return;
    before_another();
    g_next.elements(mode, n, type, indices);
}
static void draw_arrays(GLenum mode, GLint first, GLsizei n) {
    g_count.drawings++;
    if (g_w.on && join_as_triangles(mode, first, n, 0, NULL)) return;
    before_another();
    g_next.arrays(mode, first, n);
}
static Program *find(GLuint id) {
    for (int i = 0; i < PROGRAMS; i++) if (id && g_program[i].id == id) return &g_program[i];
    return NULL;
}
static void use_program(GLuint id) {
    if (!g_w.on) g_next.use_program(id);
    g_game.program = id;
    g_now = find(id);
    if (g_now && !looks_right(g_now)) g_now = NULL;
}
// (-1: the program doesn't have what the game wants to set. It asks and sets everything that any of its shaders has)
static void uniform_matrix(GLint where, GLsizei n, GLboolean turned, const GLfloat *m) {
    if (g_now && where == g_now->matrix && n == 1 && !turned) { memcpy(g_now->m, m, sizeof g_now->m); g_now->m_new = true; return; }
    if (where == -1) return;
    draw_all();
    go_direct("another matrix");
    not_kept("another matrix");
    g_next.uniform_matrix(where, n, turned, m);
}
static void uniform4(GLint where, GLsizei n, const GLfloat *v) {
    if (g_now && where == g_now->colour && n == 1) { memcpy(g_now->c, v, sizeof g_now->c); g_now->c_new = true; return; }
    if (where == -1) return;
    draw_all();
    go_direct("another colour");
    not_kept("another colour");
    g_next.uniform4(where, n, v);
}
static void bind_texture(GLenum target, GLuint id) {
    if (g_w.on && (g_game.unit > 1 || target != GL_TEXTURE_2D)) { draw_all(); go_direct("a third picture"); }
    if (!g_w.on) g_next.bind_texture(target, id);
    if (g_game.unit < 2 && target == GL_TEXTURE_2D) g_game.texture[g_game.unit] = id;
}
static void active_texture(GLenum unit) { if (!g_w.on) g_next.active_texture(unit); g_game.unit = unit - GL_TEXTURE0; }
static void bind_buffer(GLenum target, GLuint id) {
    if (!g_w.on) g_next.bind_buffer(target, id);
    if (target == GL_ARRAY_BUFFER) g_game.array = id;
    else if (target == GL_ELEMENT_ARRAY_BUFFER) g_game.elements = id;
}
static void buffer_data(GLenum target, GLsizei n, const void *data, GLenum usage) {
    const GLuint id = target == GL_ARRAY_BUFFER ? g_game.array : target == GL_ELEMENT_ARRAY_BUFFER ? g_game.elements : 0;
    void *const *p = vglBufferUser(id);
    const bool drawn = p && *p;
    forget_copy(id);
    lock();
    settle_buffer(target);
    g_next.buffer_data(target, n, data, usage);
    unlock();
    if (drawn && n > 0) copy(id, data, (uint32_t)n);
}
static void *map_buffer(GLenum target, GLenum access) {                       // the game writes into it by itself
    forget_copy(target == GL_ARRAY_BUFFER ? g_game.array : target == GL_ELEMENT_ARRAY_BUFFER ? g_game.elements : 0);
    lock();
    settle_buffer(target);
    void *at = g_next.map_buffer(target, access);
    unlock();
    return at;
}
static GLboolean unmap_buffer(GLenum target) {
    lock();
    settle_buffer(target);
    const GLboolean ok = g_next.unmap_buffer(target);
    unlock();
    return ok;
}
static void get_integer(GLenum what, GLint *out) {
    lock();
    settle_texture();
    settle_buffer(GL_ARRAY_BUFFER);
    settle_buffer(GL_ELEMENT_ARRAY_BUFFER);
    settle_program();
    g_next.get_integer(what, out);
    unlock();
}
static void pointer(GLuint i, GLint size, GLenum type, GLboolean whole, GLsizei stride, const void *at) {
    if (!g_w.on) g_next.pointer(i, size, type, whole, stride, at);
    if (i < ATTRIBUTES) g_game.a[i] = (Attribute){ g_game.array, size, type, stride, at, whole };
}
static void enable_array(GLuint i) { if (!g_w.on) g_next.enable_array(i); if (i < ATTRIBUTES) g_game.enabled |= 1u << i; }
static void disable_array(GLuint i) { if (!g_w.on) g_next.disable_array(i); if (i < ATTRIBUTES) g_game.enabled &= ~(1u << i); }
static GLuint (*g_next_glCreateShader)(GLenum kind);
static GLuint create_shader(GLenum kind) {       // (hardly ever once a town is open; making one takes several calls, so the rest of the frame goes the usual way)
    draw_all();
    go_direct("a shader comes");
    return g_next_glCreateShader(kind);
}
static void delete_program(GLuint id) {
    draw_all();
    go_direct("a shader is gone");
    not_kept("a shader is gone");
    forget_kept();
    Program *p = find(id);
    if (p) { if (p == g_now) g_now = NULL; *p = (Program){ 0 }; }
    forget_full(id);
    g_next.delete_program(id);
}
static void delete_textures(GLsizei n, const GLuint *ids) {
    draw_all();
    if (g_w.on && g_w.gone_n[1] + n > GONE) go_direct("many pictures are gone");
    if (g_w.on) {                                // what is shown just now may have them, and this frame as well
        for (GLsizei i = 0; i < n; i++) {
            if (!ids[i]) continue;
            g_w.gone[1][g_w.gone_n[1]++] = ids[i];
            for (int k = 0; k < 2; k++) if (g_game.texture[k] == ids[i]) g_game.texture[k] = 0;
        }
        return;
    }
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
    lock();
    g_next.delete_buffers(n, ids);
    if (g_w.on) g_real.array = g_real.elements = NOBODY_KNOWS;
    unlock();
}
static void tex_image(GLenum target, GLint level, GLint kind, GLsizei w, GLsizei h, GLint edge, GLenum format, GLenum type, const void *data) {
    draw_all();
    not_kept("a picture comes");
    hand_wait();                                 // (vitaGL may give the old one back)
    lock();
    settle_texture();
    g_next.tex_image(target, level, kind, w, h, edge, format, type, data);
    unlock();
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
// Into a page whose pictures are squeezed. What doesn't begin at a block is the nothing beside a picture: the rest of its last block is empty already
static bool g_squeezed;
void batch_squeezed(bool on) { g_squeezed = on; }
typedef struct { uint8_t *page; const uint8_t *from; int x, y, w, h; } Blocks;
static void put_blocks(const void *args) { const Blocks *b = args; squeezed_into(b->page, b->x, b->y, b->from, b->w, b->h); }
static void make_blocks(const void *args) { const Blocks *b = args; squeeze_into(b->page, b->x, b->y, (const uint16_t *)(const void *)b->from, b->w, b->h); }
static bool put_squeezed(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum type, const void *data) {
    int side;
    uint8_t *page = gl_squeezes() && target == GL_TEXTURE_2D && !level ? vglTextureBlocks(&side) : NULL;
    if (!page) return false;
    const int right = x + w, low = y + h, from_x = (x + 3) & ~3, from_y = (y + 3) & ~3;
    if (type != GL_UNSIGNED_SHORT_4_4_4_4 || !data || x < 0 || y < 0 || right > side || low > side || from_x >= right || from_y >= low) return true;
    // (all of `nothing` is the same, so it may be read from its beginning)
    const Blocks b = { page, data, from_x, from_y, right - from_x, low - from_y };
    if (g_squeezed) hand_do(put_blocks, &b, sizeof b, squeezed_size(w, h));
    else hand_do(make_blocks, &b, sizeof b, (uint32_t)w * (uint32_t)h * 2);
    if (!g_aside) hand_wait();                   // (who said nothing takes what it is copied from back at once)
    return true;
}
static void tex_sub_image(GLenum target, GLint level, GLint x, GLint y, GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
    draw_all();
    not_kept("a picture comes");
    lock();
    settle_texture();
    if (!put_squeezed(target, level, x, y, w, h, type, data) && !copy_aside(target, level, x, y, w, h, format, type, data)) {
        hand_wait();                             // (the hand may still have an older picture for the same place, and would come last)
        g_next.tex_sub_image(target, level, x, y, w, h, format, type, data);
    }
    unlock();
}
// Blending is set before nearly every drawing, mostly to what it is already. (At the start of a frame nothing is taken for granted.)
static void blend_function(GLenum from, GLenum to) {
    if (g_game.b.from == from && g_game.b.to == to) return;
    draw_all();
    if (!g_w.on) g_next.blend_function(from, to);
    g_is.from = g_game.b.from = from;
    g_is.to = g_game.b.to = to;
}
static void turn(GLenum what, bool on) {
    int i = 0;
    while (i < SWITCHES && g_game.b.what[i] != what && g_game.b.what[i]) i++;
    if (i < SWITCHES && g_game.b.what[i] == what && g_game.b.on[i] == on) return;
    draw_all();
    if (!g_w.on) (on ? g_next.enable : g_next.disable)(what);
    if (i < SWITCHES) { g_game.b.what[i] = what; g_game.b.on[i] = on; }
    for (i = 0; i < SWITCHES && g_is.what[i] && g_is.what[i] != what;) i++;
    if (i < SWITCHES) { g_is.what[i] = what; g_is.on[i] = on; }
    else { go_direct("too much is on or off"); not_kept("too much is on or off"); if (!g_w.on) (on ? g_next.enable : g_next.disable)(what); }
}
static void enable(GLenum what) { turn(what, true); }
static void disable(GLenum what) { turn(what, false); }
// What counts for everything that is drawn after it
#define BEFORE(args, names, call) \
    static void (*g_next_##call)args; \
    static void before_##call args { draw_all(); not_kept(#call); lock(); g_next_##call names; unlock(); }
#define UNIFORM(args, names, call) \
    static void (*g_next_##call)args; \
    static void before_##call args { if (where == -1) return; draw_all(); go_direct(#call); not_kept(#call); g_next_##call names; }
static void (*g_next_glLinkProgram)(GLuint a);
static void before_glLinkProgram(GLuint a) { draw_all(); not_kept("glLinkProgram"); forget_full(a); lock(); g_next_glLinkProgram(a); unlock(); }
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform1fv)
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform2fv)
UNIFORM((GLint where, GLsizei b, const GLfloat *c), (where, b, c), glUniform3fv)
static void cull(GLenum which) {
    if (g_w.on && g_game.cull == which) return;
    draw_all();
    not_kept("glCullFace");
    g_game.cull = g_w.look.cull = which;
    if (!g_w.on) g_next.cull(which);
}
static void front(GLenum way) {
    if (g_w.on && g_game.front == way) return;
    draw_all();
    not_kept("glFrontFace");
    g_game.front = g_w.look.front = way;
    if (!g_w.on) g_next.front(way);
}
static void clear(GLbitfield what) {
    draw_all();
    not_kept("glClear");
    if (g_w.on) {
        List *l = &g_list[g_w.writes];
        g_w.look.b = g_is;
        if (l->ops < OPS && l->withs < LOOKS) {
            Op *o = &l->op[l->ops++];
            l->with[l->withs] = g_w.look;
            *o = (Op){ .at = (int)what, .n = -1, .with = (uint8_t)l->withs++ };
            memcpy(o->colour, g_game.clear, sizeof o->colour);
            return;
        }
        go_direct("too much of it");
    }
    g_next.clear(what);
}
static void clear_colour(uint32_t r, uint32_t g, uint32_t b, uint32_t a) {       // (floats in integers' registers)
    memcpy(g_game.clear, (uint32_t[4]){ r, g, b, a }, sizeof g_game.clear);
    if (!g_w.on) g_next.clear_colour(r, g, b, a);
}
static void view(GLint x, GLint y, GLsizei w, GLsizei h) {
    const GLint to[4] = { x, y, w, h };
    if (g_w.on && !memcmp(g_game.view, to, sizeof to)) return;
    draw_all();
    not_kept("glViewport");
    memcpy(g_game.view, to, sizeof to);
    lock();
    g_next.view(x, y, w, h);
    if (g_w.on) glGetIntegerv(GL_VIEWPORT, g_w.look.view);
    unlock();
}
static void cut(GLint x, GLint y, GLsizei w, GLsizei h) {
    const GLint to[4] = { x, y, w, h };
    if (g_w.on && !memcmp(g_game.cut, to, sizeof to)) return;
    draw_all();
    not_kept("glScissor");
    memcpy(g_game.cut, to, sizeof to);
    lock();
    g_next.cut(x, y, w, h);
    if (g_w.on) glGetIntegerv(GL_SCISSOR_BOX, g_w.look.cut);
    unlock();
}
static void uniform1i(GLint where, GLint b) {
    if (where == -1) return;
    if (g_w.on && g_now && !b && g_now->sampler_known && where == g_now->sampler) return;
    draw_all();
    if (b) go_direct("another picture's place");
    not_kept("glUniform1i");
    lock();
    settle_program();
    g_next.uniform1i(where, b);
    unlock();
    if (g_now && !b) { g_now->sampler = where; g_now->sampler_known = true; }
    else if (g_now && where == g_now->sampler) g_now->sampler_known = false;
}
static void uniform1f(GLint where, uint32_t b) {                              // (b: a float in an integer's register)
    if (where == -1) return;
    float f;
    memcpy(&f, &b, sizeof f);
    const bool least = g_now && where == g_now->least;
    if (g_w.on && least && g_now->a_known && g_now->a == f) return;
    draw_all();
    if (!least) go_direct("glUniform1f");
    not_kept("glUniform1f");
    if (least) { g_now->a = f; g_now->a_known = true; }
    if (!g_w.on) g_next.uniform1f(where, b);
}
static void parameter(GLenum a, GLenum b, uint32_t c) {
    draw_all();
    not_kept("glTexParameterf");
    lock();
    settle_texture();
    g_next.parameter(a, b, c);
    unlock();
}
// The other calls: they need nothing that was drawn before, but the graphics for themselves
#define ALONE(ret, args, names, call) \
    static ret (*g_next_##call)args; \
    static ret alone_##call args { lock(); ret r = g_next_##call names; unlock(); return r; }
#define ALONE_VOID(args, names, call) \
    static void (*g_next_##call)args; \
    static void alone_##call args { lock(); g_next_##call names; unlock(); }
ALONE_VOID((GLsizei a, GLuint *b), (a, b), glGenBuffers)
ALONE_VOID((GLsizei a, GLuint *b), (a, b), glGenTextures)
ALONE_VOID((GLuint a, GLenum b, GLint *c), (a, b, c), glGetProgramiv)
ALONE_VOID((GLuint a, GLuint b), (a, b), glAttachShader)
ALONE_VOID((GLuint a, GLuint b, const GLchar *c), (a, b, c), glBindAttribLocation)
ALONE_VOID((uint32_t a), (a), glLineWidth)
ALONE_VOID((GLuint a), (a), glDeleteShader)
ALONE(GLint, (GLuint a, const GLchar *b), (a, b), glGetUniformLocation)
ALONE(GLuint, (void), (), glCreateProgram)

void batch_program(unsigned id, bool texture, bool vertex_colour) {
    Program *p = find(id);
    for (int i = 0; i < PROGRAMS && !p; i++) if (!g_program[i].id) p = &g_program[i];
    if (!p) return;
    *p = (Program){ .id = id, .texture = texture, .vertex_colour = vertex_colour, .least = -1, .sampler = -1, .m = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
}

#define ENTRY(call, mine, next) { #call, (void *)mine, (void **)(void *)&next }
#define ENTRY_BEFORE(call) ENTRY(call, before_##call, g_next_##call)
#define ENTRY_ALONE(call) ENTRY(call, alone_##call, g_next_##call)
void batch_install(void) {
    static const struct { const char *name; void *mine; void **next; } calls[] = {
        ENTRY(glUseProgram, use_program, g_next.use_program), ENTRY(glUniformMatrix4fv, uniform_matrix, g_next.uniform_matrix), ENTRY(glUniform4fv, uniform4, g_next.uniform4),
        ENTRY(glBindTexture, bind_texture, g_next.bind_texture), ENTRY(glActiveTexture, active_texture, g_next.active_texture), ENTRY(glBindBuffer, bind_buffer, g_next.bind_buffer),
        ENTRY(glBufferData, buffer_data, g_next.buffer_data), ENTRY(glMapBufferOES, map_buffer, g_next.map_buffer), ENTRY(glVertexAttribPointer, pointer, g_next.pointer), ENTRY(glEnableVertexAttribArray, enable_array, g_next.enable_array),
        ENTRY(glDisableVertexAttribArray, disable_array, g_next.disable_array), ENTRY(glDrawElements, draw_elements, g_next.elements), ENTRY(glDrawArrays, draw_arrays, g_next.arrays),
        ENTRY(glDeleteProgram, delete_program, g_next.delete_program), ENTRY(glDeleteTextures, delete_textures, g_next.delete_textures),
        ENTRY(glDeleteBuffers, delete_buffers, g_next.delete_buffers), ENTRY(glTexImage2D, tex_image, g_next.tex_image), ENTRY(glTexSubImage2D, tex_sub_image, g_next.tex_sub_image),
        ENTRY(glEnable, enable, g_next.enable), ENTRY(glDisable, disable, g_next.disable), ENTRY(glBlendFunc, blend_function, g_next.blend_function), ENTRY(glCullFace, cull, g_next.cull), ENTRY(glFrontFace, front, g_next.front), ENTRY(glClear, clear, g_next.clear), ENTRY(glClearColor, clear_colour, g_next.clear_colour), ENTRY_BEFORE(glLinkProgram),
        ENTRY(glUniform1i, uniform1i, g_next.uniform1i), ENTRY(glUniform1f, uniform1f, g_next.uniform1f), ENTRY(glTexParameterf, parameter, g_next.parameter), ENTRY_BEFORE(glUniform1fv), ENTRY_BEFORE(glUniform2fv), ENTRY_BEFORE(glUniform3fv),
        ENTRY(glViewport, view, g_next.view), ENTRY(glScissor, cut, g_next.cut), ENTRY(glGetIntegerv, get_integer, g_next.get_integer), ENTRY(glUnmapBufferOES, unmap_buffer, g_next.unmap_buffer),
        ENTRY_ALONE(glGenBuffers), ENTRY_ALONE(glGenTextures), ENTRY_ALONE(glGetProgramiv), ENTRY_ALONE(glAttachShader), ENTRY_ALONE(glBindAttribLocation), ENTRY_ALONE(glLineWidth),
        ENTRY_ALONE(glDeleteShader), ENTRY_ALONE(glGetUniformLocation), ENTRY_ALONE(glCreateProgram), ENTRY(glCreateShader, create_shader, g_next_glCreateShader) };
    enum { CALLS = sizeof calls / sizeof *calls };
    static SymEntry table[CALLS + 1];
    for (int i = 0; i < CALLS; i++) {
        *calls[i].next = sym_lookup(calls[i].name);
        if (!*calls[i].next) { LOGW("gl", "%s is missing: every drawing is done by itself", calls[i].name); return; }
        table[i] = (SymEntry){ calls[i].name, calls[i].mine };
    }
    sym_override_table(table);
}
