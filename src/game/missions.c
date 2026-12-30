// The game's missions, for finding out why one can't be finished.
//
// The game keeps all its missions, 8,300 of the 13,500 in its scripts, in one tree: those of an event whose files aren't loaded are missing. Each is an
// object with a state, a list of what it needs, and a list of tasks, which is only read from the scripts when somebody asks for it.
// Nothing about a mission is written down here: names, people, needs and tasks are read out of the running game each time the page is opened.
//
// A part is started the way the game does it: put back to its beginning (what its scripts do with "reset quest"), then begun, with its talk. Only the
// question whether all it needs is met can be left out. So nothing else changes: no level, no other mission, no building is made up. And a task
// is finished the way donuts finish it: it gets a mark for it, and the game does the rest.
//
// Missions that could never be finished are put right here as well: see "can never be finished" below.
//
// To know whether a mission is broken or the town just hasn't got what it needs, the log says for each one that was started here what was missing, and how it gets on.
#include "missions.h"
#include "game.h"
#include "packed.h"
#include "../core/log.h"
#include "../core/settings.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MANAGER 0x1a462e0u                       // all missions
#define DATA 0x1a455b8u                          // at 68: all people there are
#define TOWN 0xf096fcu                           // Town *(void)
#define QUEST_KIND 0x19e6cd4u                    // a mission's table of functions
#define COUNT_SIGNS 0x119a3c0u                   // int (signs, who, set of kinds): how many pictures are over a building or somebody that are none of these kinds
#define IS_OVER 0x1194b88u                       // bool (whom a sign belongs to, who)
#define FIND_MISSION 0xeddbf0u                    // Quest *(manager, number of its name)
#define TITLE 0x102a608u                         // const char *(quest)
#define READ_TASKS 0x1037f8cu                    // void (quest + 52, quest)
#define RESET 0x102a720u                         // void (quest, true): to the state before
#define BEGIN 0x102baa8u                         // void (quest), in state 2
#define FIND_PERSON 0x1083ef8u                   // Person *(people, &name)
#define IN_TOWN 0xffde54u                        // person in the town, or NULL: (town, his number)
#define TASK_TEXT 0xd28594u                      // void (task, text)
#define TASK_LOOKS 0xd27890u                     // void (task): is it done now?
#define QUEST_LOOKS 0x102e56cu                   // bool (quest, task or NULL): goes on when all are done
#define MAY_BEGIN 0x102aec8u                     // bool (quest, whatever it needs): begins it if it may
#define PAGE 0xd24994u                           // Quest *(pages): the part that a window with several shows
#define NUMBER_OF_NAME 0x12daea4u                // uint32_t (name, length)
#define FREE 0x198cbf0u
#define NAME 0x12dae48u                          // const char *(&number)

typedef struct Object { const uintptr_t *functions; } Object;
typedef struct { Object **first, **last, **room; } Objects;
typedef struct Task Task;
typedef struct Link { struct Link *next, *before; Task *it; } Link;
typedef struct { uint32_t name, end; } FileName;
typedef struct { uint32_t a[10], who, b, kind; } Talk;                       // kind 1: a person is tapped to begin it, he has a "!"
typedef struct Quest {
    const uintptr_t *functions;
    uint32_t a[2], number, queue;
    uint16_t times;
    uint8_t state, once;
    uint32_t b[7];
    void *unread;                                // its tasks, still in the script
    struct { Link *first, *last; int n; } tasks;  // (the last one leads back here)
    uint8_t c[5], are_read, d[2];
    Objects needs, begins;                       // begins: what one taps to begin it
    uint32_t e[2];
    Talk *talk;                                  // before the tasks, or NULL
    uint32_t h[11];
    struct Quest *parent;                        // the one that shows this one in its window
    uint32_t g[2];
    FileName icon;
    uint32_t name;
    uint32_t f[4];
    uint32_t flags;
    uint8_t land, talks;                         // talks: which of its scripts runs, 0: none
} Quest;
typedef struct { uint32_t a[10], who; uint32_t b, kind; } Beginning;         // kind 1: a person
typedef struct { const uintptr_t *functions; uint32_t a[3]; uint8_t negated; } Need;
struct Task { const uintptr_t *functions; uint32_t a[15]; Quest *of; uint32_t b[11]; uint8_t c[2], state, d; uint32_t flags; Objects jobs; uint32_t e; Object *person; };         // (the last three: when it wants a job done)
typedef struct { const uintptr_t *functions; uint32_t a[8]; uint32_t number; } Person;
typedef struct { const uintptr_t *functions; uint32_t a; Objects parts, needs; } Job;
typedef struct { uint32_t a[2], name; } Page;                                // a: when it is this one's turn
typedef struct { Page **first, **last; } Pages;                              // the parts that a window shows, one after the other
typedef struct TreeNode { struct TreeNode *right, *left, *up; uint32_t color; Quest *it; } TreeNode;
typedef struct { uint32_t a[22], less; TreeNode *last, *first, *root; uint32_t color, size; } Manager;
#if __SIZEOF_POINTER__ == 4
_Static_assert(offsetof(Quest, state) == 22 && offsetof(Quest, unread) == 52 && offsetof(Quest, tasks.first) == 56 && offsetof(Quest, are_read) == 73 && offsetof(Quest, needs) == 76 &&
               offsetof(Quest, begins) == 88 && offsetof(Quest, talk) == 108 && offsetof(Quest, parent) == 156 && offsetof(Talk, who) == 40 && offsetof(Talk, kind) == 48 && offsetof(Quest, icon) == 168 && offsetof(Quest, name) == 176 && offsetof(Quest, flags) == 196 && offsetof(Quest, talks) == 201, "the game's layout");
_Static_assert(offsetof(Beginning, who) == 40 && offsetof(Beginning, kind) == 48 && offsetof(Need, negated) == 16 && offsetof(Task, of) == 64 && offsetof(Task, state) == 114 &&
               offsetof(Task, flags) == 116 && offsetof(Task, jobs) == 120 && offsetof(Task, person) == 136 && offsetof(Person, number) == 36 && offsetof(Job, needs) == 20 && offsetof(Page, name) == 8 && offsetof(Manager, first) == 96 && offsetof(Manager, size) == 108, "the game's layout");
#endif
enum { DELETED = 1, NOT_YET = 1, CAN_BEGIN = 2, RUNS = 3, COMPLETED = 5 };         // a mission's states (DELETED: a mark). After RUNS come 4 and those from 6 on: "Goal complete!" waits for a tap
enum { TASK_RUNS = 1, TASK_ENDS = 4, TASK_DONE = 5, BOUGHT = 0x800, DONE_ANYWAY = 0x1800, LEFT_OUT = 0x8000 };        // a task's states and marks
enum { WHEN_IDLE = 0x400 };                      // a mark of a mission: it begins when nothing else is open
enum { DO_MET = 14, TASK_IS_DONE = 11, TASK_IS_OVER = 12 };         // places in their tables of functions
enum { PERSON_TITLE = 5, FACE = 22, FACES = 316 };

static uintptr_t g_base;
#define CALL(at, type) ((type)(g_base + (at)))

static const char *name_of(uint32_t number) { return number ? CALL(NAME, const char *(*)(const uint32_t *))(&number) : ""; }
static const char *class_of(const void *o) { return ((const char *const *)(*(const uintptr_t *const *)o)[-1])[1]; }
static bool is_a(const void *o, const char *what) { return !strcmp(class_of(o), what); }
static const char *title_of(Quest *q) { const char *t = CALL(TITLE, const char *(*)(Quest *))(q); return t ? t : ""; }

// ---- the lists ---------------------------------------------------------------------------------------------------------------------
typedef struct { Quest *quest; const char *name; uint32_t who; uint16_t base, number; bool hidden; } Part;       // base: so many letters of the name are those of all parts
typedef struct { int first, n; uint32_t who; bool hidden, runs; } Mission;
typedef struct { uint32_t who; char title[40]; const char *face; int n; } PersonRow;
static Part *g_part;
static Mission *g_mission;
static PersonRow *g_person;
static uint16_t *g_row;                          // the missions of the person that was asked for last
static int g_parts, g_missions, g_people, g_rows, g_rows_of = -1;

static char small(char c) { return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c; }
static int compare(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) { const int d = (uint8_t)small(a[i]) - (uint8_t)small(b[i]); if (d || !a[i]) return d; }
    return 0;
}
static bool digit(char c) { return c >= '0' && c <= '9'; }
// "FreeLunch_2_NoBart" is part 2 of "FreeLunch". Without a number (or with a year) it is one of its own
static void take_apart(Part *p) {
    const size_t n = strlen(p->name);
    p->base = (uint16_t)n;
    p->number = 0;
    for (size_t end = n; end > 3; end--) {
        if (!digit(p->name[end - 1])) continue;
        size_t at = end;
        while (at && digit(p->name[at - 1])) at--;
        if (end - at > 2 || at < 3 || !compare(p->name + end, "hour", 4)) { end = at + 1; continue; }
        p->number = (uint16_t)atoi(p->name + at);
        while (at > 1 && p->name[at - 1] == '_') at--;
        if (at > 5 && !compare(p->name + at - 4, "part", 4)) at -= 4; else if (at > 3 && !compare(p->name + at - 2, "pt", 2)) at -= 2;
        while (at > 1 && p->name[at - 1] == '_') at--;
        p->base = (uint16_t)at;
        return;
    }
}
static bool same_mission(const Part *a, const Part *b) { return a->base == b->base && !compare(a->name, b->name, a->base); }
static int by_name(const void *a, const void *b) {
    const Part *x = a, *y = b;
    const int d = compare(x->name, y->name, x->base < y->base ? x->base : y->base);
    if (d) return d;
    if (x->base != y->base) return x->base - y->base;
    return x->number != y->number ? x->number - y->number : compare(x->name, y->name, 200);
}
static int by_title(const void *a, const void *b) { return compare(((const PersonRow *)a)->title, ((const PersonRow *)b)->title, 40); }

static const TreeNode *next_node(const TreeNode *n) {
    if (n->right) { for (n = n->right; n->left; n = n->left) {} return n; }
    const TreeNode *up = n->up;
    while (n == up->right) { n = up; up = up->up; }
    return n->right != up ? up : n;
}
static Manager *manager(void) { return g_base ? *(Manager **)(g_base + MANAGER) : NULL; }
static bool is_mission(const Quest *q) { return q->functions == (const uintptr_t *)(g_base + QUEST_KIND) && !(q->flags & DELETED) && q->name; }
#define EACH_MISSION(q) for (const TreeNode *t = manager()->first, *end = (const TreeNode *)(const void *)&manager()->last; t != end; t = next_node(t)) if (is_mission(t->it) && ((q) = t->it))

static Person *person_of(uint32_t who) {
    char *data = *(char **)(g_base + DATA);
    return who && data ? CALL(FIND_PERSON, Person *(*)(void *, const uint32_t *))(*(void **)(data + 68), &who) : NULL;
}
static bool in_town(const Person *p) {
    void *town = CALL(TOWN, void *(*)(void))();
    return town && CALL(IN_TOWN, void *(*)(void *, uint32_t))(town, p->number) != NULL;
}
static void person_title(uint32_t who, char *out, size_t n) {
    Person *p = person_of(who);
    const char *t = p ? ((const char *(*)(Person *))p->functions[PERSON_TITLE])(p) : NULL;
    snprintf(out, n, "%s", t && *t ? t : name_of(who));
}

static void forget(void) {
    free(g_part); free(g_mission); free(g_person); free(g_row);
    g_part = NULL; g_mission = NULL; g_person = NULL; g_row = NULL;
    g_parts = g_missions = g_people = g_rows = 0;
    g_rows_of = -1;
}
void missions_close(void) { forget(); }
static bool runs(const Quest *q) { return q->state >= RUNS && q->state != COMPLETED; }

bool missions_open(void) {
    forget();
    if (!manager() || game_stage() != GAME_IN_TOWN || !manager()->size) return false;
    const uint64_t t0 = plat_ms();
    const size_t most = manager()->size;
    g_part = malloc(most * sizeof *g_part);
    g_mission = malloc(most * sizeof *g_mission);
    g_row = malloc(most * sizeof *g_row);
    g_person = malloc((MISSIONS_PEOPLE + 1200) * sizeof *g_person);
    if (!g_part || !g_mission || !g_row || !g_person) { forget(); return false; }
    Quest *q;
    EACH_MISSION(q) {
        Part *p = &g_part[g_parts++];
        *p = (Part){ .quest = q, .name = name_of(q->name) };
        const Beginning *const *b = (const Beginning *const *)q->begins.first, *const *last = (const Beginning *const *)q->begins.last;
        for (; b != last && !p->who; b++) if ((*b)->kind == 1) p->who = (*b)->who;
        p->hidden = !p->who && !q->icon.name;
        take_apart(p);
    }
    qsort(g_part, (size_t)g_parts, sizeof *g_part, by_name);
    for (int i = 0; i < g_parts; i++) {
        if (!i || !same_mission(&g_part[i - 1], &g_part[i])) g_mission[g_missions++] = (Mission){ .first = i, .hidden = true };
        Mission *m = &g_mission[g_missions - 1];
        m->n++;
        if (!m->who) m->who = g_part[i].who;     // (only some parts say who; the first that does is right for all)
        if (!g_part[i].hidden) m->hidden = false;
        if (runs(g_part[i].quest)) m->runs = true;
    }
    static const char *const groups[MISSIONS_PEOPLE] = { "All, A to Z", "Running now", "No character", "Hidden helpers" };
    for (int i = 0; i < MISSIONS_PEOPLE; i++) { g_person[i] = (PersonRow){ 0 }; snprintf(g_person[i].title, sizeof g_person[i].title, "%s", groups[i]); }
    g_people = MISSIONS_PEOPLE;
    for (int i = 0; i < g_missions; i++) {
        const Mission *m = &g_mission[i];
        g_person[MISSIONS_ALL].n += !m->hidden;
        g_person[MISSIONS_RUNNING].n += m->runs && !m->hidden;
        g_person[MISSIONS_NOBODY].n += !m->hidden && !m->who;
        g_person[MISSIONS_HIDDEN].n += m->hidden;
        if (!m->who) continue;
        int k = MISSIONS_PEOPLE;
        while (k < g_people && g_person[k].who != m->who) k++;
        if (k == g_people) {
            if (g_people == MISSIONS_PEOPLE + 1200) continue;
            g_person[g_people++] = (PersonRow){ .who = m->who };
            person_title(m->who, g_person[k].title, sizeof g_person[k].title);
        }
        g_person[k].n++;
    }
    qsort(g_person + MISSIONS_PEOPLE, (size_t)(g_people - MISSIONS_PEOPLE), sizeof *g_person, by_title);
    LOGI("mission", "%d missions with %d parts, of %d people; the list took %u ms", g_missions, g_parts, g_people - MISSIONS_PEOPLE, (unsigned)(plat_ms() - t0));
    return true;
}

int missions_people(void) { return g_people; }
const char *missions_person(int person) { return g_person[person].title; }
int missions_of(int person) { return g_person[person].n; }

// The game's texts: the letters are elsewhere, or right after the first word when they are few
typedef struct { char *text; union { char *end; struct { uint8_t length; char here[7]; }; }; } GameText;
static void drop(GameText *t) { if (t->text != t->here) CALL(FREE, void (*)(void *))(t->text); }

const char *missions_face(int person) {
    static char face[64];
    Person *p = person_of(g_person[person].who);
    Object **skin = p ? **(Object ****)(void *)((char *)p + FACES) : NULL;
    if (!skin || !*skin) return NULL;
    GameText t = { .text = NULL };
    t.text = t.here;
    ((void (*)(Object *, GameText *))(*skin)->functions[FACE])(*skin, &t);
    snprintf(face, sizeof face, "%s", t.text);
    drop(&t);
    return *face ? face : NULL;
}

static const Mission *mission_at(int person, int i) {
    if (g_rows_of != person) {
        g_rows = 0;
        g_rows_of = person;
        for (int k = 0; k < g_missions; k++) {
            const Mission *m = &g_mission[k];
            if (person == MISSIONS_ALL ? !m->hidden : person == MISSIONS_RUNNING ? m->runs && !m->hidden : person == MISSIONS_NOBODY ? !m->hidden && !m->who : person == MISSIONS_HIDDEN ? m->hidden : m->who == g_person[person].who)
                g_row[g_rows++] = (uint16_t)k;
        }
    }
    return &g_mission[g_row[i]];
}
static Part *part_at(int person, int mission, int part) { return &g_part[mission_at(person, mission)->first + part]; }
char missions_letter(int person, int i) {
    const char c = person < 0 ? (i < MISSIONS_PEOPLE ? ' ' : g_person[i].title[0]) : g_part[mission_at(person, i)->first].name[0];
    return small(c);
}
const char *missions_name(int person, int mission, int part) {
    return person < g_people && mission < missions_of(person) && part < mission_at(person, mission)->n ? part_at(person, mission, part)->name : NULL;
}
int missions_parts(int person, int mission) { return mission_at(person, mission)->n; }

void missions_title(int person, int mission, char *out, size_t n) {
    const Mission *m = mission_at(person, mission);
    const char *title = "";
    for (int i = 0; i < m->n && !*title; i++) title = title_of(g_part[m->first + i].quest);
    if (!*title) { snprintf(out, n, "%.*s", g_part[m->first].base, g_part[m->first].name); return; }
    snprintf(out, n, "%s", title);
    // "A Free Lunch, Pt. 1": without its end
    size_t at = strlen(out);
    while (at && out[at - 1] == ' ') out[--at] = 0;
    if (m->n < 2 || !at || !digit(out[at - 1])) return;
    while (at && digit(out[at - 1])) at--;
    while (at && (out[at - 1] == ' ' || out[at - 1] == '.')) at--;
    size_t word = at;
    while (word && out[word - 1] != ' ' && out[word - 1] != ',') word--;
    if (at - word >= 2 && at - word <= 6 && word) at = word;
    while (at && (out[at - 1] == ' ' || out[at - 1] == ',' || out[at - 1] == '-')) at--;
    if (at) out[at] = 0;
}

// ---- one part -------------------------------------------------------------------------------------------------------------------------
static bool met(const Object *o);
static bool too_early(const Quest *q);
static PartState state_of(const Quest *q) {
    if (runs(q) || q->talks) return PART_RUNS;
    if (q->state == COMPLETED || q->times) return PART_DONE;
    for (Object **k = q->needs.first; k != q->needs.last; k++) if (!met(*k)) return PART_NOT_YET;
    return too_early(q) ? PART_NOT_YET : PART_CAN_BEGIN;
}

PartState missions_part(int person, int mission, int part, char *title, size_t n) {
    Part *p = part_at(person, mission, part);
    const char *t = title_of(p->quest);
    char all[96];
    missions_title(person, mission, all, sizeof all);
    if (!*t) snprintf(title, n, "%s", p->name);
    else {
        const size_t same = strlen(all);
        const char *rest = mission_at(person, mission)->n > 1 && !strncmp(t, all, same) ? t + same : t;
        while (*rest == ' ' || *rest == ',' || *rest == '-') rest++;
        const char *variant = p->name + p->base;                               // "_2_NoBart": there are two of part 2, and the title is the same
        while (*variant == '_' || digit(*variant)) variant++;
        if (!compare(variant, "part", 4)) variant += 4; else if (!compare(variant, "pt", 2)) variant += 2;
        while (*variant == '_' || digit(*variant)) variant++;
        snprintf(title, n, *variant ? "%s (%s)" : "%s", *rest ? rest : t, variant);
    }
    return state_of(p->quest);
}

static void read_tasks(Quest *q) {
    if (q->are_read) return;
    q->are_read = 1;
    if (q->unread) CALL(READ_TASKS, void (*)(void *, Quest *))(&q->unread, q);
}
static const Link *end_of(const Quest *q) { return (const Link *)(const void *)&q->tasks; }
#define EACH_TASK(l, q) for (const Link *l = (read_tasks(q), (q)->tasks.first); l != end_of(q); l = l->next) if (!(l->it->flags & LEFT_OUT))

static bool met(const Object *o) { const Need *n = (const Need *)(const void *)o; return (((int (*)(const Need *))n->functions[DO_MET])(n) & 0xff) != (n->negated != 0); }
static bool is_done(Task *t) { return t->state == TASK_DONE || t->state == TASK_ENDS || (t->flags & DONE_ANYWAY) || (t->state >= TASK_RUNS && (((int (*)(Task *))t->functions[TASK_IS_DONE])(t) & 0xff)); }
// Its scripts name a job that isn't in the game: then any job of that person counts for it (0x10f6bbc), though none in his list has a mark
static bool is_any(const Task *t) { return is_a(t, "20CompleteJobObjective") && t->jobs.first == t->jobs.last; }

// "19VariableRequirement" -> "Variable"
static void plain(const char *class, char *out, size_t n) {
    while (digit(*class)) class++;
    const char *end = strstr(class, "Requirement");
    if (!end || end == class) end = strstr(class, "Objective");
    if (!end) end = class + strlen(class);
    size_t k = 0;
    for (const char *c = class; c < end && k + 2 < n; c++) {
        if (c > class && *c >= 'A' && *c <= 'Z') out[k++] = ' ';
        out[k++] = c > class ? small(*c) : *c;
    }
    out[k] = 0;
}
static Quest *quest_named(uint32_t name) {        // (speed.c has a table for it)
    Quest *q = name && manager() ? CALL(FIND_MISSION, Quest *(*)(Manager *, uint32_t))(manager(), name) : NULL;
    return q && is_mission(q) ? q : NULL;
}
static void need_text(const Object *o, char *out, size_t n) {
    const uint32_t *w = (const uint32_t *)(const void *)o;
    const char *const not = ((const Need *)(const void *)o)->negated ? "Not " : "";
    char what[48];
    if (is_a(o, "16LevelRequirement")) snprintf(out, n, "%sLevel %u", not, (unsigned)w[6]);
    else if (is_a(o, "16QuestRequirement") || is_a(o, "22ActiveQuestRequirement") || is_a(o, "23QuestStartedRequirement")) {
        const uint32_t name = w[6];
        Quest *q = quest_named(name);
        const char *t = q ? title_of(q) : "";
        snprintf(out, n, "%s%s%s", is_a(o, "16QuestRequirement") ? *not ? "Not done: " : "Done: " : *not ? "Doesn't run: " : "Runs: ", *t ? t : name_of(name), q || met(o) ? "" : " (not in the game)");
    } else if (is_a(o, "20CharacterRequirement") || is_a(o, "28CharacterUnlockedRequirement")) {
        char who[40];                            // (6: his name; 7, 8: that of a costume he wears or has)
        person_title(w[6], who, sizeof who);
        snprintf(out, n, "%s%s%s", *who ? who : "Somebody", w[7] || w[8] ? ", with a costume" : "", *not ? " not here" : "");
    } else if (is_a(o, "23LogicWrapperRequirement")) {
        const Objects *of = (const Objects *)(uintptr_t)w[6];
        const Object *first = NULL;
        for (Object **k = of->first; k != of->last && !first; k++) if (!met(*k)) first = *k;
        if (first) need_text(first, what, sizeof what); else snprintf(what, sizeof what, "%d things", (int)(of->last - of->first));
        snprintf(out, n, "%s%s %s", not, w[7] == 1 || w[7] == 0 ? "All of:" : "One of:", what);
    } else if (is_a(o, "15TimeRequirement")) snprintf(out, n, "%s", *not ? "Not in the time of its event" : "In the time of its event");
    else { plain(class_of(o), what, sizeof what); snprintf(out, n, "%s%s", not, what); }
}
static void task_text(Task *t, char *out, size_t n) {
    GameText g = { .text = NULL };
    g.text = g.here;
    CALL(TASK_TEXT, void (*)(Task *, GameText *))(t, &g);
    if (*g.text) snprintf(out, n, "%s", g.text); else plain(class_of(t), out, n);
    drop(&g);
}
// Whom the task needs, when he isn't in this town
static const char *who_is_missing(const Task *t) {
    const Person *p = is_a(t, "20CompleteJobObjective") ? (const Person *)(const void *)t->person : NULL;
    return p && !in_town(p) ? ((const char *(*)(const Person *))p->functions[PERSON_TITLE])(p) : NULL;
}

// Why a task can't be done now, though its mission runs; false: it can be. (A building that isn't there is no reason: the player can put it there)
static bool is_blocked(const Task *t, char *why, size_t n) {
    if (!is_a(t, "20CompleteJobObjective")) return false;
    const char *who = who_is_missing(t);
    if (who) { snprintf(why, n, "%s isn't in this town", who); return true; }
    if (is_any(t)) return false;
    char first[64] = "";
    for (Object **k = t->jobs.first; k != t->jobs.last; k++) {
        const Job *j = (const Job *)(const void *)*k;
        Object **need = j->needs.first;
        while (need != j->needs.last && met(*need)) need++;
        if (need == j->needs.last) return false;
        if (!*first) need_text(*need, first, sizeof first);
    }
    snprintf(why, n, "first it needs: %s", first);
    return true;
}
static bool needs_are_met(const Quest *q) {
    for (Object **k = q->needs.first; k != q->needs.last; k++) if (!met(*k)) return false;
    return true;
}
// The same, but somebody who went away afterwards doesn't count: who puts a house into the storage puts away those who live there as well, and the mission
// waits for them. "Do it" in its window opens the storage at that house then
static bool began_rightly(const Quest *q) {
    for (Object **k = q->needs.first; k != q->needs.last; k++) {
        if (met(*k)) continue;
        if (!is_a(*k, "20CharacterRequirement") || ((const Need *)(const void *)*k)->negated) return false;
        const Person *p = person_of(((const uint32_t *)(const void *)*k)[6]);
        if (!p || in_town(p)) return false;      // (he is there, but not in the costume that it asks for)
    }
    return true;
}
// For the mission with this name (its state is as it is): what stops it. false: nothing
bool missions_why(const char *name, char *why, size_t n) {
    Quest *q = quest_named(CALL(NUMBER_OF_NAME, uint32_t (*)(const char *, size_t))(name, strlen(name)));
    if (q) EACH_TASK(l, q) if (!is_done(l->it) && is_blocked(l->it, why, n)) return true;
    return false;
}

enum { WATCHED = 16 };
static struct { uint32_t name; uint8_t state, talks; uint32_t done; uint64_t since; bool told, at_once; } g_watched[WATCHED];             // those started here; done: a bit for each task
static int g_watch_next;

// Whom the player has to tap before it goes on; 0: nobody
static uint32_t waits_for(const Quest *q) {
    if (q->talks != 1 || !q->talk || q->talk->kind != 1) return 0;
    for (int i = 0; i < WATCHED; i++) if (g_watched[i].name == q->name && g_watched[i].at_once) return 0;
    return q->talk->who;
}
static void look(Quest *q, PartLook *out) {
    memset(out, 0, sizeof *out);
    out->state = state_of(q);
    out->times = q->times;
    out->speaks = q->talks != 0;
    if (waits_for(q)) person_title(waits_for(q), out->tap, sizeof out->tap);
    for (Object **k = q->needs.first; k != q->needs.last; k++) {
        const bool ok = met(*k);
        out->missing += !ok;
        if (out->n >= PART_LINES - 1) continue;
        out->line[out->n].kind = LINE_NEED;
        out->line[out->n].state = ok ? LINE_OK : LINE_MISSING;
        need_text(*k, out->line[out->n++].text, sizeof out->line[0].text);
    }
    if (too_early(q)) {
        out->missing++;
        out->line[out->n].kind = LINE_NEED;
        out->line[out->n].state = LINE_MISSING;
        snprintf(out->line[out->n++].text, sizeof out->line[0].text, "The part before it");
    }
    int task = 0;
    EACH_TASK(l, q) {
        task++;
        const bool ok = out->state != PART_NOT_YET && out->state != PART_CAN_BEGIN && (out->state == PART_DONE || is_done(l->it));
        out->tasks_left += !ok;
        if (out->n == PART_LINES) continue;
        out->line[out->n].kind = LINE_TASK;
        out->line[out->n].task = task - 1;
        out->line[out->n].state = ok ? LINE_OK : is_any(l->it) ? LINE_ANY : LINE_MISSING;
        task_text(l->it, out->line[out->n++].text, sizeof out->line[0].text);
    }
}
void missions_look(int person, int mission, int part, PartLook *out) { look(part_at(person, mission, part)->quest, out); }

// ---- starting and finishing ------------------------------------------------------------------------------------------------------------
static uint32_t done_bits(Quest *q) { uint32_t bits = 0, bit = 1; EACH_TASK(l, q) { if (is_done(l->it)) bits |= bit; bit <<= 1; } return bits; }
static void watch(const Quest *q, bool at_once) {
    int k = 0;
    while (k < WATCHED && g_watched[k].name != q->name) k++;
    if (k == WATCHED) { k = g_watch_next; g_watch_next = (g_watch_next + 1) % WATCHED; }
    memset(&g_watched[k], 0, sizeof g_watched[k]);
    g_watched[k].name = q->name;
    g_watched[k].since = plat_ms();
    g_watched[k].at_once = at_once;
}

bool missions_start(int person, int mission, int part, StartHow how) {
    Quest *q = part_at(person, mission, part)->quest;
    if (game_stage() != GAME_IN_TOWN) return false;
    const char *name = name_of(q->name);
    PartLook now;
    look(q, &now);
    if (how == START_FAIR && now.missing) { LOGI("mission", "%s: not started, %d of the things it needs are missing", name, now.missing); return false; }
    if (q->state != NOT_YET && q->state != CAN_BEGIN) CALL(RESET, void (*)(Quest *, int))(q, 1);
    read_tasks(q);
    q->state = CAN_BEGIN;
    LOGI("mission", "%s (%s): started from the menu, %s", name, title_of(q), now.missing ? "though not all it needs is there: a task that can't be done needn't be a mistake" : how == START_ANYWAY ? "with all it needs, but at once" : "with all it needs, as in the game");
    for (int i = 0; i < now.n; i++)
        if (now.line[i].kind == LINE_TASK || now.line[i].state != LINE_OK) LOGI("mission", "  %s: %s", now.line[i].kind == LINE_NEED ? "missing" : now.line[i].state == LINE_ANY ? "task, for which any job of his will do" : "task", now.line[i].text);
    watch(q, how == START_ANYWAY);
    // Many begin when somebody with a "!" is tapped. Without the game's conditions there is no waiting for that either
    const uint32_t marks = q->flags, kind = q->talk ? q->talk->kind : 0;
    if (how == START_ANYWAY) { q->flags &= ~(uint32_t)WHEN_IDLE; if (q->talk) q->talk->kind = 0; }
    CALL(BEGIN, void (*)(Quest *))(q);
    q->flags |= marks & WHEN_IDLE;
    if (q->talk) q->talk->kind = kind;
    g_rows_of = -1;                              // (what runs now is another list)
    return true;
}

static void finish_task(Task *t) {
    char text[64];
    task_text(t, text, sizeof text);
    LOGI("mission", "%s: \"%s\" counts as done", name_of(t->of->name), text);
    t->flags |= BOUGHT;                          // (as donuts do it, 0xd27e44, but without a price)
    CALL(TASK_LOOKS, void (*)(Task *))(t);
}
bool missions_finish(int person, int mission, int part, int task) {
    Quest *q = part_at(person, mission, part)->quest;
    if (q->state != RUNS || q->talks) return false;
    Task *wanted[PART_LINES];
    int n = 0, at = 0;
    EACH_TASK(l, q) { if ((task < 0 || at == task) && !is_done(l->it) && n < PART_LINES) wanted[n++] = l->it; at++; }
    for (int i = 0; i < n && q->state == RUNS; i++) finish_task(wanted[i]);
    if (q->state == RUNS) CALL(QUEST_LOOKS, int (*)(Quest *, Task *))(q, NULL);
    return n > 0;
}
bool missions_where(const char *name, int *person, int *mission, int *part) {
    for (*person = MISSIONS_ALL; *person <= MISSIONS_HIDDEN; *person += MISSIONS_HIDDEN - MISSIONS_ALL)
        for (*mission = 0; *mission < missions_of(*person); ++*mission) for (*part = 0; *part < missions_parts(*person, *mission); ++*part)
            if (!strcmp(part_at(*person, *mission, *part)->name, name)) return true;
    return false;
}

// ---- missions that can never be finished ------------------------------------------------------------------------------------------------------
// They are put right when the player wants that ("mission-fix" in the settings; the question is in ui/fixmenu.c). Four kinds; the first three were found by going through all 13,556 missions
// of the scripts, what runs in four real towns, and playing all 8,126 that are loaded one after the other:
//  - TOO EARLY. For the game a mission that it hasn't loaded is one that is done: done ones are let go in the end. But neither does it load the hidden helpers of an event
//    that is over. The last part of "The End" waits for such a helper only, which waits for the part before it. So when that event wasn't on, the part began by itself in
//    every town from level 5 on, and couldn't be finished: its window showed the first part, which had never begun. With the fix it waits for the part before it.
//  - ALONE. Tasks that need EA's servers: to have friends, to log in to Origin. They count as done. (Visiting somebody is no such task: "Other Springfield" is always there.)
//  - TICKET. "Build a Kwik-E-Mart": when it has been there for long, the task is over once nothing is to be collected there. The game asks whether a picture is over the
//    building, but for a list of those that are always there. It forgets the scratch ticket (kind 30). So as long as there was a ticket to buy, the prize was
//    given and the mission was never done, and the part after it didn't come. With the fix the ticket doesn't count.
//  - LOST. It runs though what it needs isn't there, and a task can't be done: somebody isn't in this town, or the game doesn't offer the job. So it is put back, and begins again
//    when its time has come. A part begun out of its turn ends up here. (Not one whose person was only put into the storage with his house: that one waits, see began_rightly().) Looked for among all that run, but only when the player asks: a mission put back begins anew.
// (One that has all its tasks done and still runs isn't stuck: it waits in the game's queue until the talks before it are over. Looking again from here would only disturb that.)
static const struct { const char *name, *before; } g_orders[] = { { "Denouement_5", "Denouement_4" } };
static const char *const g_alones[] = { "FriendsWithBenefits01", "FriendsWithBenefits02", "FriendsWithBenefits03", "FriendsWithBenefits04", "FriendsWithBenefits05", "WelcomeToOrigin" };
static const char *const g_tickets[] = { "SaturdayNightFever02", "PoliceTank_3", "WhoNeedsTheKwikEMart" };
enum { ORDERS = sizeof g_orders / sizeof *g_orders, ALONES = sizeof g_alones / sizeof *g_alones, TICKETS = sizeof g_tickets / sizeof *g_tickets };
static struct { uint32_t name, before; } g_order[ORDERS];
static uint32_t g_alone[ALONES], g_ticket[TICKETS];
static int (*g_may_begin)(Quest *q, int force);

FixChoice missions_fix_choice(void) { const int k = settings_number("mission-fix", FIX_NOT_ASKED); return k < FIX_NOT_ASKED || k > FIX_ON ? FIX_NOT_ASKED : (FixChoice)k; }
void missions_fix_choose(FixChoice c) { settings_set_number("mission-fix", c); }

static bool is_too_early(const Quest *q) {
    for (int i = 0; i < ORDERS; i++) {
        if (q->name != g_order[i].name) continue;
        const Quest *before = quest_named(g_order[i].before);
        return before && before->state != COMPLETED && !before->times;
    }
    return false;
}
static bool too_early(const Quest *q) { return is_too_early(q) && missions_fix_choice() == FIX_ON; }
static int may_begin(Quest *q, int force) { return too_early(q) ? 0 : g_may_begin(q, force); }

static Quest *early_one(int i) { Quest *q = quest_named(g_order[i].name); return q && q->state == RUNS && !q->talks && is_too_early(q) ? q : NULL; }
static bool needs_servers(const Task *t) { return is_a(t, "20FriendCountObjective") || is_a(t, "21OriginSigninObjective"); }
static Quest *alone_one(int i) {
    Quest *q = quest_named(g_alone[i]);
    if (!q || q->state != RUNS || q->talks) return NULL;
    EACH_TASK(l, q) if (needs_servers(l->it) && !is_done(l->it)) return q;
    return NULL;
}
typedef struct { uint32_t a[62]; char *of; uint32_t b[9]; int kind; } Sign;
#if __SIZEOF_POINTER__ == 4
_Static_assert(offsetof(Sign, of) == 248 && offsetof(Sign, kind) == 288, "the game's layout");
#endif
typedef struct SignNode { struct SignNode *right, *left, *up; uint32_t color, key; Sign *it; } SignNode;
typedef struct { uint32_t a[5]; SignNode *end, *first; } Signs;              // (a tree as that of the missions: its end is at 20)
enum { SCRATCH_TICKET = 30, PRIZE_GIVEN = 4 };   // PRIZE_GIVEN: a mission's state: only the last thing at a building is still to be collected
static int (*g_count_signs)(Signs *signs, const void *who, const void *kinds);
static bool g_no_tickets;                        // (for missions_stuck(): as if the fix was on)
static int count_signs(Signs *signs, const void *who, const void *kinds) {
    int n = g_count_signs(signs, who, kinds);
    if (!n || (!g_no_tickets && missions_fix_choice() != FIX_ON)) return n;
    const TreeNode *end = (const TreeNode *)(const void *)&signs->end;
    for (const TreeNode *t = (const TreeNode *)(const void *)signs->first; t != end && n; t = next_node(t)) {
        const Sign *s = ((const SignNode *)(const void *)t)->it;
        if (s->kind == SCRATCH_TICKET && (CALL(IS_OVER, int (*)(const void *, const void *))(s->of + 8, who) & 0xff)) n--;
    }
    return n;
}
static Task *ticket_task(int i) {                // the task that is over but for a scratch ticket
    Quest *q = quest_named(g_ticket[i]);
    if (!q || q->state != PRIZE_GIVEN || q->talks) return NULL;
    EACH_TASK(l, q) {
        if (l->it->state != TASK_ENDS || !is_a(l->it, "17BuildingObjective")) continue;
        g_no_tickets = true;
        const bool over = ((int (*)(Task *))l->it->functions[TASK_IS_OVER])(l->it) & 0xff;
        g_no_tickets = false;
        if (over) return l->it;
    }
    return NULL;
}

static bool is_lost(Quest *q, char *why, size_t n) {
    if (q->state != RUNS || q->talks || !q->icon.name || began_rightly(q)) return false;
    EACH_TASK(l, q) if (!is_done(l->it) && is_blocked(l->it, why, n)) return true;
    return false;
}
// All that run, for the log: what a player sends when a mission gives him trouble
static void tell_all(void) {
    Quest *q;
    int n = 0;
    EACH_MISSION(q) {
        if (!runs(q) || !q->icon.name) continue;
        char why[96] = "";
        bool blocked = false;
        n++;
        LOGI("mission", "runs: %s (%s), state %d%s, %s", name_of(q->name), title_of(q), q->state, q->talks ? ", talks" : "", needs_are_met(q) ? "with all it needs" : "though not all it needs is there");
        EACH_TASK(l, q) {
            if (is_done(l->it)) continue;
            char text[64];
            task_text(l->it, text, sizeof text);
            blocked = is_blocked(l->it, why, sizeof why);
            LOGI("mission", "  to do: %s%s%s%s", text, blocked ? ": NOT POSSIBLE, " : "", blocked ? why : "", blocked && who_is_missing(l->it) ? " (is his house in the storage? \"Do it\" shows it)" : "");
        }
    }
    LOGI("mission", "%d missions run", n);
}

// Those that are all right but can't go on now: one of them in a line for the player, how many in all
int missions_waiting(char *out, size_t size) {
    int n = 0;
    *out = 0;
    if (!g_base || game_stage() != GAME_IN_TOWN || !manager()) return 0;
    Quest *q;
    EACH_MISSION(q) {
        if (q->state != RUNS || q->talks || !q->icon.name || !began_rightly(q)) continue;
        char why[40];
        EACH_TASK(l, q) if (!is_done(l->it) && is_blocked(l->it, why, sizeof why)) {
            const char *who = who_is_missing(l->it);
            if (!n++) snprintf(out, size, who ? "\"%.28s\" waits for %.20s: press \"Do it\" there." : "\"%.28s\" waits: %s.", title_of(q), who ? who : why);
            break;
        }
    }
    return n;
}

int missions_stuck(void) {
    int n = 0;
    if (!g_base || game_stage() != GAME_IN_TOWN || !manager()) return 0;
    for (int i = 0; i < ORDERS; i++) n += early_one(i) != NULL;
    for (int i = 0; i < ALONES; i++) n += alone_one(i) != NULL;
    for (int i = 0; i < TICKETS; i++) n += ticket_task(i) != NULL;
    Quest *q;
    char why[96];
    EACH_MISSION(q) n += is_lost(q, why, sizeof why);
    return n;
}

static int put_in_order(void) {
    int n = 0;
    for (int i = 0; i < ORDERS; i++) {
        Quest *q = early_one(i), *parent = q ? q->parent : NULL;
        if (!q) continue;
        LOGI("mission", "%s had begun before its time, without the parts before it: it waits for them now", name_of(q->name));
        CALL(RESET, void (*)(Quest *, int))(q, 1);
        if (parent && parent->state == RUNS && !parent->talks) CALL(RESET, void (*)(Quest *, int))(parent, 1);
        n++;
    }
    return n;
}
static int finish_alone(void) {
    int n = 0;
    for (int i = 0; i < ALONES; i++) {
        Quest *q = alone_one(i);
        if (!q) continue;
        LOGI("mission", "%s needs EA's servers: it counts as done", name_of(q->name));
        EACH_TASK(l, q) if (needs_servers(l->it) && !is_done(l->it)) { finish_task(l->it); break; }
        n++;
    }
    return n;
}
static int end_tickets(void) {
    int n = 0;
    for (int i = 0; i < TICKETS; i++) {
        Task *t = ticket_task(i);
        if (!t) continue;
        Quest *q = t->of;
        LOGI("mission", "%s waited until the scratch ticket was sold: it is done now", name_of(q->name));
        CALL(TASK_LOOKS, void (*)(Task *))(t);
        if ((q = quest_named(g_ticket[i])) && q->state == PRIZE_GIVEN) CALL(QUEST_LOOKS, int (*)(Quest *, Task *))(q, NULL);
        n++;
    }
    return n;
}
static int put_back_lost(void) {
    Quest *found[32], *q;
    char why[96];
    int n = 0;
    EACH_MISSION(q) if (n < 32 && is_lost(q, why, sizeof why)) { LOGI("mission", "%s is put back: %s", name_of(q->name), why); found[n++] = q; }
    for (int i = 0; i < n; i++) CALL(RESET, void (*)(Quest *, int))(found[i], 1);                    // (not while going through them)
    return n;
}
int missions_fix(void) {
    if (!g_base || game_stage() != GAME_IN_TOWN || !manager()) return 0;
    tell_all();
    const int early = put_in_order(), alone = finish_alone(), tickets = end_tickets(), lost = put_back_lost();
    LOGI("mission", "put right: %d had begun too early, %d needed EA's servers, %d waited for a scratch ticket, %d couldn't be done", early, alone, tickets, lost);
    return early + alone + tickets + lost;
}

// ---- the window of a story in parts ------------------------------------------------------------------------------------------------------------
// It is one mission that shows another: "part 1, as long as part 2 hasn't begun", and so on. When a later part runs without those before it, that is a part that doesn't run: its
// "Do it" did nothing, and nobody had the job. Then the one that runs is shown.
static Quest *(*g_page)(const Pages *pages);
static Quest *page(const Pages *pages) {
    Quest *shown = g_page(pages);
    if (!shown || runs(shown) || shown->state == COMPLETED || shown->times || shown->talks) return shown;
    for (Page **p = pages->first; p != pages->last; p++) {
        Quest *q = *p ? quest_named((*p)->name) : NULL;
        if (q && runs(q)) return q;
    }
    return shown;
}

// ---- how they get on --------------------------------------------------------------------------------------------------------------------
static void tell_stuck(Quest *q, const char *how) {
    EACH_TASK(l, q) {
        if (is_done(l->it)) continue;
        char text[64];
        const char *who = who_is_missing(l->it);
        task_text(l->it, text, sizeof text);
        LOGI("mission", "%s %s: \"%s\" (%s, state %d)%s%s%s", name_of(q->name), how, text, class_of(l->it), l->it->state, is_any(l->it) ? ": any job will do, the one it names isn't in the game" : "",
             who ? " needs somebody who isn't in this town: " : "", who ? who : "");
    }
}
static void watch_one(int k) {
    Quest *q = quest_named(g_watched[k].name);
    if (!q) return;
    const uint32_t done = done_bits(q);
    const char *const name = name_of(q->name);
    if (q->state != g_watched[k].state || q->talks != g_watched[k].talks) {
        static const char *const talk[5] = { "", ", the talk before it", ", the talk after it", ", a script in between", ", a script" };
        LOGI("mission", "%s: state %d%s", name, q->state, q->state == COMPLETED ? ", done" : q->state == 8 ? ", waits for \"Collect\"" : talk[q->talks > 4 ? 4 : q->talks]);
        if (waits_for(q)) { char who[40]; person_title(waits_for(q), who, sizeof who); LOGI("mission", "%s: %s has a \"!\" and waits for a tap", name, who); }
        g_watched[k].since = plat_ms();
        g_watched[k].told = false;
    }
    if (done & ~g_watched[k].done) { LOGI("mission", "%s: %d tasks are done", name, __builtin_popcount(done)); g_watched[k].since = plat_ms(); }
    g_watched[k].state = q->state;
    g_watched[k].talks = q->talks;
    g_watched[k].done = done;
    if (runs(q) && !g_watched[k].told && plat_ms() - g_watched[k].since > 60000) { g_watched[k].told = true; tell_stuck(q, "waits for a minute"); }
}
void missions_new_frame(void) {
    static uint64_t next, opened, look;
    static int turn;
    static bool told;
    const uint64_t now = plat_ms();
    if (!g_base || now < next) return;
    next = now + 250;
    if (game_stage() != GAME_IN_TOWN || !manager()) { opened = 0; return; }
    if (!opened) { opened = now; told = false; }
    if (!told && now - opened > 4000) { told = true; tell_all(); }
    // Once a town is open, and what begins later: every other second the few that are known by name are looked for
    if (now - opened > 4000 && now >= look && missions_fix_choice() == FIX_ON) { look = now + 2000; put_in_order(); finish_alone(); end_tickets(); }
    for (int i = 0; i < WATCHED; i++) { turn = (turn + 1) % WATCHED; if (g_watched[turn].name) { watch_one(turn); break; } }
}

void missions_apply(const SoModule *m) {
    static const struct { uint32_t at, code[2]; } places[] = {
        { TITLE, { 0xe92d4830u, 0xe28db008u } }, { PAGE, { 0xe92d48f0u, 0xe28db010u } }, { TOWN, { 0xe59f000cu, 0xe08f0000u } }, { READ_TASKS, { 0xe92d48f0u, 0xe28db010u } }, { RESET, { 0xe92d4bf0u, 0xe28db018u } }, { BEGIN, { 0xe92d48f0u, 0xe28db010u } }, { TASK_LOOKS, { 0xe92d4830u, 0xe28db008u } },
        { TASK_TEXT, { 0xe92d48f0u, 0xe28db010u } }, { COUNT_SIGNS, { 0xe92d4ff0u, 0xe28db01cu } }, { QUEST_LOOKS, { 0xe92d48f0u, 0xe28db010u } }, { FIND_PERSON, { 0xe92d4ff0u, 0xe28db01cu } }, { IN_TOWN, { 0xe5b03150u, 0xea000000u } }, { NAME, { 0xe92d4c10u, 0xe28db008u } }, { MAY_BEGIN, { 0xe92d4bf0u, 0xe28db018u } } };
    if (!m) return;
    for (size_t i = 0; i < sizeof places / sizeof *places; i++)
        if (memcmp((const void *)(m->base + places[i].at), places[i].code, sizeof places[i].code)) { LOGW("mission", "no list of missions: the library is not the one this was written for (%#x)", (unsigned)places[i].at); return; }
    g_base = m->base;
    for (int i = 0; i < ORDERS; i++) {
        g_order[i].name = CALL(NUMBER_OF_NAME, uint32_t (*)(const char *, size_t))(g_orders[i].name, strlen(g_orders[i].name));
        g_order[i].before = CALL(NUMBER_OF_NAME, uint32_t (*)(const char *, size_t))(g_orders[i].before, strlen(g_orders[i].before));
    }
    for (int i = 0; i < ALONES; i++) g_alone[i] = CALL(NUMBER_OF_NAME, uint32_t (*)(const char *, size_t))(g_alones[i], strlen(g_alones[i]));
    for (int i = 0; i < TICKETS; i++) g_ticket[i] = CALL(NUMBER_OF_NAME, uint32_t (*)(const char *, size_t))(g_tickets[i], strlen(g_tickets[i]));
    g_count_signs = (int (*)(Signs *, const void *, const void *))so_hook_keep(g_base + COUNT_SIGNS, (void *)count_signs);
    g_page = (Quest *(*)(const Pages *))so_hook_keep(g_base + PAGE, (void *)page);
    g_may_begin = (int (*)(Quest *, int))so_hook_keep(g_base + MAY_BEGIN, (void *)may_begin);
}
