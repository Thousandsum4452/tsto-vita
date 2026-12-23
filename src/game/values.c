// Values that have a name. "__TheGame_GameConfig:Dates:TheGame_Start__" in a script stands for what the file TheGame_GameConfig.xml says of
// TheGame_Start in its section Dates:
//
//     <Attributes><Dates><Attribute name="TheGame_Start" value="2014-05-06 08:00"/> ... </Dates> ... </Attributes>
//
// For each such name the game goes through the whole section, makes a table of everything in it, takes one value out and throws the
// table away. The first scripts of a loading name 7,600 dates, often dozens in a row from one section: half of a frame of 15 s on the Vita.
//
// Here the table of a section stays until the frame is over. That is only right for plain sections, where each line is a name and a
// value and nothing depends on anything; that is nearly all of the dates. Everything else goes the game's own way, and so does a name
// that isn't there.
#include "values.h"
#include "xml.h"
#include "../core/log.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const char *name, *value; } Value;
typedef struct Section {
    struct Section *next;
    char *key;                                   // "TheGame_GameConfig:Dates"
    uint32_t hash, rows;                         // rows: 0 when it isn't a plain one, else a power of two
    Value *row;                                  // by the name's hash, the next free one when that one is taken
} Section;
static Section *g_sections;
static pthread_t g_main;
static bool g_on;

static uint32_t hash_of(const char *s, size_t n) {
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) h = (h ^ (uint8_t)s[i]) * 16777619u;
    return h ^ h >> 15;
}
static Value *row_of(const Section *s, const char *name, size_t n) {
    uint32_t i = hash_of(name, n);
    for (;; i++) {
        Value *v = &s->row[i & (s->rows - 1)];
        if (!v->name || (!strncmp(v->name, name, n) && !v->name[n])) return v;
    }
}

// ---- the game's side -------------------------------------------------------------------------------------------------------
typedef struct { uint32_t name, folder; } FileName;
typedef struct { uint32_t a[2]; XmlDocument *document; } OpenFile;
typedef struct Told { struct Told *after, *before, *up; uint32_t color; struct { char *text; uint32_t a[2]; } key, value; } Told;
typedef struct { uint32_t a[3]; Told *root; uint32_t b[3]; } Tolds;          // a tree of what the server says, by the same names
typedef struct { uint32_t a[635]; Tolds told[2]; } Server;
_Static_assert(offsetof(Server, told) == 2540 && offsetof(Told, value) == 28 && sizeof(Tolds) == 28, "the game's layout");
typedef int (*Find)(const char *text, void *to, int bare);
static Find g_find;
static void (*g_name_file)(FileName *f, const char *text);
static void (*g_open)(OpenFile **o, const FileName *f), (*g_close)(OpenFile **o);
static void (*g_set)(void *text, const char *from, const char *to);
static Server *(*g_server)(void);

static const char *told(const Tolds *t, const char *name, size_t n) {
    for (const Told *k = t->root; k;) {
        int c = strncmp(k->key.text, name, n);
        if (!c && !k->key.text[n]) return k->value.text;
        k = c < 0 ? k->after : k->before;
    }
    return NULL;
}

// Are all its lines plain ones? Then how many they are and how long their texts, together
static bool is_plain(XmlNode *section, size_t *lines, size_t *letters) {
    if (((XmlElement *)section)->attributes) return false;                   // (one says that the game should keep the section itself)
    *lines = *letters = 0;
    for (XmlNode *n = xml_child(section, NULL); n; n = xml_next(n, NULL)) {
        const XmlAttribute *a = ((XmlElement *)n)->attributes;
        if (strcmp(xml_text(&n->value), "Attribute") || n->first || !a || !a->next || a->next->next) return false;
        const char *name = xml_attribute(n, "name", NULL), *value = xml_attribute(n, "value", NULL);
        if (!name || !value || !*name || *name == '_' || *value == '_') return false;                        // (_: a name in its turn)
        ++*lines;
        *letters += strlen(name) + strlen(value) + 2;
    }
    return true;
}

static void fill(Section *s, XmlNode *section, char *texts) {
    for (XmlNode *n = xml_child(section, NULL); n; n = xml_next(n, NULL)) {
        const char *name = xml_attribute(n, "name", NULL), *value = xml_attribute(n, "value", NULL);
        size_t a = strlen(name), b = strlen(value) + 1;
        Value *v = row_of(s, name, a);
        if (v->name) { s->rows = 0; return; }    // twice in there: that is for the game to say
        v->name = memcpy(texts, name, a + 1);
        v->value = memcpy(texts + a + 1, value, b);
        texts += a + 1 + b;
    }
}

static Section *read_section(const char *key, size_t size, uint32_t hash) {
    char file[160], *sections;
    if (size + 5 > sizeof file) return NULL;
    memcpy(file, key, size);
    file[size] = 0;
    sections = strchr(file, ':');
    char name[sizeof file];
    size_t n = (size_t)(sections - file);
    memcpy(name, file, n);
    memcpy(name + n, ".xml", 5);
    FileName f;
    OpenFile *open = NULL;
    g_name_file(&f, name);
    g_open(&open, &f);
    XmlNode *all = open && open->document ? xml_child(&open->document->node, "Attributes") : NULL, *section = all ? xml_child(all, sections + 1) : NULL;
    size_t lines = 0, letters = 0;
    bool plain = section && is_plain(section, &lines, &letters);
    uint32_t rows = plain ? 4 : 0;
    while (plain && rows < lines * 2) rows *= 2;
    Section *s = calloc(1, sizeof *s + rows * sizeof(Value) + size + 1 + (plain ? letters : 0));
    if (s) {
        s->hash = hash;
        s->rows = rows;
        s->row = (Value *)(void *)(s + 1);
        s->key = (char *)(s->row + rows);
        memcpy(s->key, key, size);
        if (plain) fill(s, section, s->key + size + 1);
        s->next = g_sections;
        g_sections = s;
    }
    g_close(&open);
    return s;
}

// "File:Section:Name", between two "__" unless it is bare
static const char *look_up(const char *text, int bare) {
    size_t n = strlen(text);
    if (!bare) {
        if (n < 9 || text[0] != '_' || text[1] != '_' || text[n - 1] != '_' || text[n - 2] != '_') return NULL;
        text += 2;
        n -= 4;
    }
    const char *a = memchr(text, ':', n), *b = a ? memchr(a + 1, ':', n - (size_t)(a + 1 - text)) : NULL;
    if (!b || a == text || b == a + 1 || b + 1 == text + n || memchr(b + 1, ':', n - (size_t)(b + 1 - text))) return NULL;
    const Server *server = g_server();           // (what it says comes first)
    for (int i = 0; i < 2; i++) { const char *value = told(&server->told[i], text, n); if (value) return value; }
    size_t size = (size_t)(b - text);
    uint32_t hash = hash_of(text, size);
    Section *s = g_sections;
    while (s && (s->hash != hash || strncmp(s->key, text, size) || s->key[size])) s = s->next;
    if (!s) s = read_section(text, size, hash);
    return s && s->rows ? row_of(s, b + 1, n - size - 1)->value : NULL;
}

static int find(const char *text, void *to, int bare) {
    const char *value = text && g_on && (bare || *text == '_') && pthread_equal(pthread_self(), g_main) ? look_up(text, bare) : NULL;
    if (!value) return g_find(text, to, bare);
    g_set(to, value, value + strlen(value));
    return 1;
}

void values_new_frame(void) {
    g_main = pthread_self();
    g_on = g_find != NULL;
    for (Section *s = g_sections, *next; s; s = next) { next = s->next; free(s); }
    g_sections = NULL;
}

#define FIND 0xce5588u
#define NAME_FILE 0x12dc014u
#define OPEN 0xc97ea8u
#define CLOSE 0xc97f80u
#define SET 0x431f54u
#define SERVER 0xc5fc98u
static const struct { uint32_t at, code[4]; } g_places[] = {
    { FIND, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd03cu, 0xe3a06000u } },
    { NAME_FILE, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe3a00000u } },
    { OPEN, { 0xe92d4c10u, 0xe28db008u, 0xe1a04000u, 0xe3a00000u } },
    { CLOSE, { 0xe92d4c10u, 0xe28db008u, 0xe5901000u, 0xe1a04000u } },
    { SET, { 0xe92d4df0u, 0xe28db018u, 0xe1a05000u, 0xe1a04000u } },
    { SERVER, { 0xe92d4c10u, 0xe28db008u, 0xe59f4020u, 0xe08f4004u } },
};

void values_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "values with a name are looked up the slow way: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    g_name_file = (void (*)(FileName *, const char *))(m->base + NAME_FILE);
    g_open = (void (*)(OpenFile **, const FileName *))(m->base + OPEN);
    g_close = (void (*)(OpenFile **))(m->base + CLOSE);
    g_set = (void (*)(void *, const char *, const char *))(m->base + SET);
    g_server = (Server *(*)(void))(m->base + SERVER);
    g_find = (Find)so_hook_keep(m->base + FIND, (void *)find);
    if (g_find) LOGI("patch", "values with a name are looked up in tables");
}
