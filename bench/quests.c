// "quest NAME": what the game knows of a mission: its state, what it needs, its tasks, and the words of each of these objects.
#include "quests.h"
#include "../src/core/log.h"
#include "../src/loader/so_loader.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#define QUESTS 0x1a462e0u
#define AT(o, type, at) (*(type *)(void *)((char *)(o) + (at)))
extern uintptr_t scorpio_base(void);
static bool readable(const void *q, size_t n) {
    static int pipes[2];
    static char w[4096];
    if (!pipes[1] && pipe(pipes)) return false;
    return write(pipes[1], q, n) == (ssize_t)n && read(pipes[0], w, n) == (ssize_t)n;
}
static const char *text_of(uint32_t id) { return ((const char *(*)(const uint32_t *))(scorpio_base() + 0x12dae48u))(&id); }
static const char *class_of(const void *p) {     // its class, when it is an object of the game with a table of functions
    const uintptr_t b = scorpio_base();
    if ((uintptr_t)p < 0x10000 || (uintptr_t)p & 3 || !readable(p, 4)) return NULL;
    const uintptr_t f = *(const uintptr_t *)p;
    if (f < b + 0x1900000 || f > b + 0x1b00000 || f & 3) return NULL;
    const uintptr_t t = ((const uintptr_t *)f)[-1];
    return t > b && t < b + 0x1b00000 && !(t & 3) ? ((const char *const *)t)[1] : NULL;
}
static void words(const char *what, const uint32_t *p, int from, int n) {
    char line[900];
    int at = 0;
    for (int i = from; i < n; i++) {
        if (!readable(p + i, 4) || !p[i]) continue;
        const char *c = class_of((const void *)(uintptr_t)p[i]);
        at += snprintf(line + at, sizeof line - (size_t)at, " +%d:%x%s%s", i * 4, p[i], c ? "=" : "", c ? c : "");
        if (at > 780) break;
    }
    LOGI("quest", "%s%s", what, line);
}
typedef struct Link { struct Link *next, *last; void *it; } Link;
void quest_show(const char *name) {
    const uintptr_t b = scorpio_base();
    char word[128];
    int len = 0;
    for (; name[len] && name[len] > ' ' && len < 127; len++) word[len] = name[len];
    word[len] = 0;
    const uint32_t id = ((uint32_t (*)(const char *, int))(b + 0x12daea4u))(word, len);
    char *m = *(char **)(b + QUESTS);
    char *q = ((char *(*)(void *, uint32_t))(b + 0xeddbf0u))(m, id);
    LOGI("quest", "%s: number %x '%s', %p %s", word, id, text_of(id), (void *)q, q ? class_of(q) : "");
    if (!q) return;
    if (!q[73]) { q[73] = 1; if (*(void **)(q + 52)) ((void (*)(void *, void *))(b + 0x1037f8cu))(q + 52, q); }
    LOGI("quest", "state %d, script %d, times %d, flags %x, title '%s'", q[22], q[201], *(uint16_t *)(q + 20), *(uint32_t *)(q + 196), ((const char *(*)(void *))(b + 0x102a608u))(q));
    words("itself", (uint32_t *)q, 0, 51);
    for (void ***r = *(void ****)(q + 76); r != *(void ****)(q + 80); r++) {
        char s[80];
        snprintf(s, sizeof s, "needs %s (%x) met %d not %d:", class_of(*r), (unsigned)((*(uintptr_t **)*r)[14] - b), ((int (*)(void *))((*(uintptr_t **)*r)[14]))(*r), ((uint8_t *)*r)[16]);
        words(s, (uint32_t *)*r, 1, 24);
    }
    if (q[73]) for (Link *l = ((Link *)(q + 56))->next; l != (Link *)(q + 56); l = l->next) {
        char s[80];
        snprintf(s, sizeof s, "task %s state %d:", class_of(l->it), ((uint8_t *)l->it)[114]);
        words(s, l->it, 1, 60);
        if (!strcmp(class_of(l->it), "20CompleteJobObjective")) for (uint32_t **j = ((uint32_t ***)l->it)[30]; j != ((uint32_t ***)l->it)[31]; j++) words("  its job", *j, 0, 80);
    }
}

void quest_force(const char *word, int state, int talks) {
    const uintptr_t b = scorpio_base();
    char *q = ((char *(*)(void *, uint32_t))(b + 0xeddbf0u))(*(char **)(b + QUESTS), ((uint32_t (*)(const char *, int))(b + 0x12daea4u))(word, (int)strlen(word)));
    if (q) { q[22] = (char)state; q[201] = (char)talks; }
}

// The tasks of a mission that is under way: class, state, marks
static const char *tasks_of(char *q) {
    static char line[700];
    int at = 0;
    *line = 0;
    if (q[73]) for (Link *l = ((Link *)(q + 56))->next; l != (Link *)(q + 56) && at < 600; l = l->next)
        at += snprintf(line + at, sizeof line - (size_t)at, " %s/%d/%x", class_of(l->it), ((uint8_t *)l->it)[114], ((uint32_t *)l->it)[29]);
    return line;
}
// "quests": every mission the game has loaded, with its state: name, number in the scripts, state, times
typedef struct Node { struct Node *right, *left, *up; uint32_t color; char *it; } Node;
void quests_list(const char *path) {
    const uintptr_t b = scorpio_base();
    char *m = *(char **)(b + QUESTS);
    FILE *f = fopen(path, "w");
    if (!f) return;
    for (Node *n = *(Node **)(m + 96), *end = (Node *)(void *)(m + 92); n != end;) {
        if (*(uintptr_t *)n->it == b + 0x19e6cd4u) fprintf(f, "%s %s %d %d %d %x%s\n", text_of(*(uint32_t *)(n->it + 176)), class_of(n->it), *(int *)(n->it + 12), n->it[22], *(uint16_t *)(n->it + 20), *(uint32_t *)(n->it + 196), n->it[22] == 3 || n->it[22] == 8 ? tasks_of(n->it) : "");
        if (n->right) { for (n = n->right; n->left; n = n->left) {} continue; }
        Node *up = n->up;
        while (n == up->right) { n = up; up = up->up; }
        n = n->right != up ? up : n;
    }
    fclose(f);
}

// "calm": why finished missions wait (0xedd3fc): the state of the game, the talk, and what is still to be shown
void quests_calm(void) {
    const uintptr_t b = scorpio_base();
    char *m = *(char **)(b + QUESTS), *talk = *(char **)(b + 0x1a45a64u), *x = *(char **)(b + 0x1a45554u);
    LOGI("calm", "calm %d; starts waiting %d, ends waiting %d; talk %s: %d; %s: at 64 %d, at 112 %d", ((int (*)(void *))(b + 0xedd3fcu))(m) & 0xff, *(int *)(void *)(m + 264), *(int *)(void *)(m + 280),
         talk && class_of(talk) ? class_of(talk) : "?", talk ? ((int (*)(void *))(b + 0x114900cu))(talk) & 0xff : -1, x && class_of(x) ? class_of(x) : "?", x ? *(int *)(void *)(x + 64) : -1, x ? *(int *)(void *)(x + 112) : -1);
    if (talk) words("talk", (uint32_t *)(void *)talk, 0, 40);
    if (x) words("x", (uint32_t *)(void *)x, 0, 40);
    if (x) for (int at = 48; at <= 112; at += 4) { char *l = readable(x + at, 4) ? *(char **)(void *)(x + at) : NULL; if (l && readable(l, 32) && class_of(*(void **)(void *)(l + 8))) words("  in it", *(uint32_t **)(void *)(l + 8), 0, 40); }
}
// "signs": the pictures above the buildings, with their kinds (288): what "is its money collected?" goes by (0xdbbf7c)
void quests_signs(void) {
    const uintptr_t b = scorpio_base();
    char *all = *(char **)(b + 0xdbc11cu + 0xc8994cu);
    if (!all) return;
    Node *end = (Node *)(void *)(all + 20);
    for (Node *n = *(Node **)(void *)(all + 24); n != end;) {
        char *s = ((char **)(void *)n)[5], *of = AT(s, char *, 248);
        LOGI("sign", "kind %d of thing %d %d %d %d %d %d", AT(s, int, 288), of ? AT(of, int, 8) : 0, of ? AT(of, int, 12) : 0, of ? AT(of, int, 16) : 0, of ? AT(of, int, 20) : 0, of ? AT(of, int, 24) : 0, of ? AT(of, int, 28) : 0);
        n = ((Node *(*)(Node *))(b + 0x13688a0u))(n);
    }
}
// ---- "playall FILE OUT": the missions named in FILE one after the other: begun at once, whatever they need; their tasks count as done; what is said is tapped away.
// OUT says how each came to its end, or where it stopped. A crash: the last line of OUT names it --------------------------------------------------
#include "../src/game/game.h"
#include "../src/game/spots.h"
#include "../src/platform/platform.h"
#include <stdlib.h>
void bench_go_fast(int times);
static FILE *g_names, *g_out;
static char g_name[128];
static uint32_t g_id;
static int g_frame, g_still, g_shape, g_tap;
static uint64_t g_since;
static char *find(uint32_t id) { const uintptr_t b = scorpio_base(); char *m = *(char **)(b + QUESTS); return m ? ((char *(*)(void *, uint32_t))(b + 0xeddbf0u))(m, id) : NULL; }
static bool gone_or_done(char *q) { return !q || (AT(q, uint32_t, 196) & 1) || q[22] == 5 || (AT(q, uint16_t, 20) && q[22] != 3 && !q[201]); }
void quests_play(const char *names, const char *out) {
    g_names = fopen(names, "r");
    g_out = fopen(out, "a");
    if (getenv("BENCH_FAST")) bench_go_fast(atoi(getenv("BENCH_FAST")));
    LOGI("playall", "%s", names);
}
static bool next_one(void) {
    const uintptr_t b = scorpio_base();
    if (!fgets(g_name, sizeof g_name, g_names)) { fprintf(g_out, "ALL\n"); fclose(g_out); fclose(g_names); g_names = NULL; LOGI("playall", "all of them"); return false; }
    g_name[strcspn(g_name, "\r\n ")] = 0;
    g_id = ((uint32_t (*)(const char *, int))(b + 0x12daea4u))(g_name, (int)strlen(g_name));
    char *q = find(g_id);
    fprintf(g_out, "%s ", g_name);
    fflush(g_out);
    g_frame = g_still = 0;
    g_shape = -1;
    g_since = plat_us();
    if (!q || class_of(q) == NULL) { fprintf(g_out, "GONE\n"); g_id = 0; return true; }
    if (q[22] != 1 && q[22] != 2) ((void (*)(void *, int))(b + 0x102a720u))(q, 1);
    if (!q[73]) { q[73] = 1; if (AT(q, void *, 52)) ((void (*)(void *, void *))(b + 0x1037f8cu))(q + 52, q); }
    AT(q, uint16_t, 20) = 0;
    q[22] = 2;
    char *talk = AT(q, char *, 108);
    const uint32_t marks = AT(q, uint32_t, 196), kind = talk ? AT(talk, uint32_t, 48) : 0;
    AT(q, uint32_t, 196) = marks & ~0x400u;
    if (talk) AT(talk, uint32_t, 48) = 0;
    ((void (*)(void *))(b + 0x102baa8u))(q);
    if (!(q = find(g_id))) return true;
    AT(q, uint32_t, 196) |= marks & 0x400u;
    if (talk && AT(q, char *, 108) == talk) AT(talk, uint32_t, 48) = kind;
    return true;
}
bool quests_plays(void) {                        // one frame; false: nothing is to be played
    const uintptr_t b = scorpio_base();
    if (!g_names) return false;
    // Only what is open is tapped: who talks; else a window's button nearest to the middle of its lower part, and in turn "back". A finger for a frame, then away for one
    static short x, y;
    const int k = g_tap++ % 4;
    const char *all = *(char **)(b + 0x1a459f4u), *state = *(char **)(b + 0x1a459f0u);
    const int window = state ? *(const int *)(state + 8) : -1;
    if (k == 0) {
        x = -1;
        bool talks = false;
        for (int i = 8; i <= 11; i++) { const char *w = all ? *(char *const *)(all + 68 + 4 * i) : NULL; talks = talks || (w && w[105]); }       // eMenu_Dialogue...: left, without a face, large, right
        if (talks) { x = 480; y = 115; }
        else {
            // The game's own mark that it shows something (0xedd3fc looks at it as well). Its wide buttons are "OK" and "Collect"; the small ones tell something, and are left alone
            const char *front = *(char **)(b + 0x1a45554u);
            const char *view = *(char **)(b + 0x1a45728u), *camera = view ? *(char *const *)(view + 112) : NULL;       // (it rests while a window is open, as in pad.c)
            bool shows = front && AT(front, int, 112);
            const bool elsewhere = window != -1 || game_stage() != GAME_IN_TOWN || !camera || !camera[192];
            const int turn = g_tap / 4;
            const char *moves = all ? *(char *const *)(all + 68 + 4 * 6) : NULL;        // eMenu_ReorganizeOptions: a prize that is to be put somewhere
            shows = shows || (moves && moves[105]);
            // ("Back" asks in the town whether the game is to be left: only for the store, and for what isn't the town)
            if (window == 91 || ((game_stage() != GAME_IN_TOWN || !camera || !camera[192]) && turn % 7 == 6)) game_back();
            else if (shows || elsewhere) {
                static Spot s[200];
                int wide[40], n = 0;
                const int all_n = spots_find(s, 200);
                const uint32_t away = spots_number("MoveCancelButton");               // a prize that is to be put somewhere: into the storage
                for (int i = 0; i < all_n && n < 40; i++) {
                    const int cx = s[i].x + s[i].w / 2, cy = s[i].y + s[i].h / 2;
                    if (!s[i].list && s[i].in_list < 0 && s[i].w >= 70 && cx >= 200 && cx <= 760 && cy >= 90 && cy <= 520) wide[n++] = i;
                }
                for (int i = 1; i < n; i++) for (int k = i; k && s[wide[k]].x > s[wide[k - 1]].x; k--) { const int t = wide[k]; wide[k] = wide[k - 1]; wide[k - 1] = t; }
                for (int i = 0; i < all_n; i++) if (s[i].name == away && s[i].x > 0) { wide[0] = i; n = 1; }
                if (n) { const Spot *c = &s[wide[turn % (n + 1) % n]]; x = (short)(c->x + c->w / 2); y = (short)(c->y + c->h / 2); }
            }
        }
        if (x >= 0) game_touch(0, 0, x, y);
    } else if (k == 2 && x >= 0) game_touch(2, 0, x, y);
    if (!g_id) return next_one();
    char *q = find(g_id);
    g_frame++;
    if (gone_or_done(q)) { fprintf(g_out, "OK %d %u\n", g_frame, (unsigned)((plat_us() - g_since) / 1000)); g_id = 0; return true; }
    const int shape = q[22] << 8 | (uint8_t)q[201];
    if (shape != g_shape) { g_shape = shape; g_still = 0; }
    if (q[22] == 3 && !q[201] && g_still == 2)
        for (Link *l = ((Link *)(q + 56))->next, *n; l != (Link *)(q + 56); l = n) {
            n = l->next;
            char *t = l->it;
            if ((uint8_t)t[114] >= 4 || (AT(t, uint32_t, 116) & 0x9800u)) continue;
            AT(t, uint32_t, 116) |= 0x800u;
            ((void (*)(void *))(b + 0xd27890u))(t);
            if (find(g_id) != q || q[22] != 3) break;
        }
    if (++g_still > 500) { fprintf(g_out, "STOPS window %d state %d script %d%s\n", window, q[22], (uint8_t)q[201], tasks_of(q)); fflush(g_out); g_id = 0; }
    return true;
}

// "doable OUT": every mission that is loaded, as if it ran: which of its tasks couldn't be done in this town, and why
#include "../src/game/missions.h"
void quests_doable(const char *path) {
    const uintptr_t b = scorpio_base();
    char *m = *(char **)(b + QUESTS);
    FILE *f = fopen(path, "w");
    int n = 0, bad = 0;
    if (!f) return;
    for (Node *t = *(Node **)(m + 96), *end = (Node *)(void *)(m + 92); t != end; t = ((Node *(*)(Node *))(b + 0x13688a0u))(t)) {
        char *q = t->it, why[96];
        if (*(uintptr_t *)q != b + 0x19e6cd4u || (AT(q, uint32_t, 196) & 1)) continue;
        const char state = q[22];
        const char *name = text_of(AT(q, uint32_t, 176));
        q[22] = 3;
        if (missions_why(name, why, sizeof why)) { fprintf(f, "%s|%d|%s\n", name, AT(q, int, 12), why); bad++; }
        q[22] = state;
        n++;
    }
    fclose(f);
    LOGI("quest", "%d missions looked at, %d have a task that couldn't be done here", n, bad);
}
