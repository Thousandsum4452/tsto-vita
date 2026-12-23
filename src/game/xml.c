// The game's XML documents, read and searched faster. On its way to a town the game reads some 80 MB of them.
//
// 1. Looking up an attribute or a child by its name: each name along the way cost three calls.
// 2. Reading a document. tinyxml2 goes over each piece of the text two or three times, asks for every node whether it is a comment, a
//    CDATA, a declaration..., and takes the memory for each from a list. It was a fifth of the whole loading. xml_read() goes over the text
//    once and makes the same nodes, in the same memory, so that everything of the game that works on a document works on these.
//    It only does what is in order: whenever something is wrong or unusual the game's own reader starts again from the beginning, and
//    says what it says. (bench/check_xml.c compares the two.)
#include "xml.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdlib.h>
#include <string.h>

// ---- 1. looking things up --------------------------------------------------------------------------------------------------
enum { NOT_READY = 0x100, LINE_ENDS = 2, ENTITIES = 1, TO_ELEMENT = 6 };     // of an XmlText; a place in a node's table of functions
static const char *(*g_make_ready)(XmlText *t);

static inline const char *text_of(XmlText *t) { return t->flags & NOT_READY ? g_make_ready(t) : t->text; }
const char *xml_text(XmlText *t) { return text_of(t); }
static inline bool same(const char *a, const char *b) {
    if (a == b) return true;
    while (*a == *b) { if (!*a) return true; a++; b++; }
    return false;
}

const char *xml_attribute(XmlNode *e, const char *name, const char *value) {
    for (XmlAttribute *a = ((XmlElement *)e)->attributes; a; a = a->next) {
        const char *is = text_of(&a->name);
        if (is[0] != name[0] || !same(is, name)) continue;
        const char *v = text_of(&a->value);
        return !value || same(v, value) ? v : NULL;
    }
    return NULL;
}
static uintptr_t *g_element, *g_attribute, *g_text, *g_comment, *g_declaration, *g_unknown;                  // the tables of functions
static XmlNode *element(XmlNode *n) { return n->functions == g_element ? n : ((XmlNode *(*)(XmlNode *))n->functions[TO_ELEMENT])(n); }
static XmlNode *first_named(XmlNode *n, const char *name) {
    for (; n; n = n->next) {
        if (name && !(n->value.flags & NOT_READY) && !same(n->value.text ? n->value.text : "", name)) continue;
        XmlNode *e = element(n);
        if (e && (!name || same(text_of(&e->value), name))) return e;
    }
    return NULL;
}
XmlNode *xml_child(XmlNode *n, const char *name) { return first_named(n->first, name); }
XmlNode *xml_next(XmlNode *n, const char *name) { return first_named(n->next, name); }

// ---- 2. reading a document ------------------------------------------------------------------------------------------------
// Memory for the nodes: a few big blocks for each kind. The document gives them back with those it makes itself.
enum { MOST_BLOCKS = 128 };
typedef struct { size_t each; int made, blocks; char *at, *end; void *block[MOST_BLOCKS]; } Room;
typedef struct { size_t block_size; Room elements, attributes, texts, others; } Rooms;

static void *take(Rooms *rooms, Room *r) {
    if (r->at == r->end) {
        size_t n = rooms->block_size / r->each * r->each;
        char *block = r->blocks < MOST_BLOCKS ? malloc(n) : NULL;
        if (!block) return NULL;
        r->block[r->blocks++] = r->at = block;
        r->end = block + n;
    }
    void *p = r->at;
    r->at += r->each;
    r->made++;
    return p;
}
static void drop_blocks(Room *r) { while (r->blocks) free(r->block[--r->blocks]); }

static bool hand_over(XmlPool *pool, Room *r) {
    if (!pool->used) {                           // (from an earlier reading into this document)
        while (pool->n) free(pool->blocks[--pool->n]);
        pool->free = NULL;
    }
    if (pool->n + r->blocks > pool->room) {
        int room = (pool->n + r->blocks) * 2;
        void **more = malloc((size_t)room * sizeof *more);
        if (!more) return false;
        memcpy(more, pool->blocks, (size_t)pool->n * sizeof *more);
        if (pool->blocks != pool->first_blocks) free(pool->blocks);
        pool->blocks = more;
        pool->room = room;
    }
    memcpy(&pool->blocks[pool->n], r->block, (size_t)r->blocks * sizeof *r->block);
    pool->n += r->blocks;
    r->blocks = 0;
    pool->used += r->made;
    pool->made += r->made;
    if (pool->most < pool->used) pool->most = pool->used;
    return true;
}

// What a character is or ends
enum { SPACE = 1, STARTS_NAME = 2, IN_NAME = 4, ENDS_DOUBLE = 8, ENDS_SINGLE = 16, ENDS_TEXT = 32 };
static uint8_t g_kind[256];
static void make_kinds(void) {
    for (int c = 0; c < 256; c++) {
        bool letter = (c & 0xdf) >= 'A' && (c & 0xdf) <= 'Z' && c < 128, digit = c >= '0' && c <= '9';
        uint8_t k = 0;
        if (c == ' ' || (c >= 9 && c <= 13)) k |= SPACE;
        if (letter || c >= 128 || c == ':' || c == '_') k |= STARTS_NAME | IN_NAME;
        if (digit || c == '.' || c == '-') k |= IN_NAME;
        if (c == 0 || c == '&' || c == '\r') k |= ENDS_DOUBLE | ENDS_SINGLE | ENDS_TEXT;
        if (c == '"') k |= ENDS_DOUBLE;
        if (c == '\'') k |= ENDS_SINGLE;
        if (c == '<') k |= ENDS_TEXT;
        g_kind[c] = k;
    }
}
static inline bool is(char c, uint8_t kind) { return g_kind[(uint8_t)c] & kind; }

// Up to the character `last`, which becomes the end of the text. An & or a \r in it needs work: the game does that when it is asked for.
static inline char *read_until(XmlText *t, char *p, char last, uint8_t ends, uint32_t work) {
    t->text = p;
    t->flags = 0;
    for (;; p++) {
        while (!is(*p, ends)) p++;
        if (*p == last) break;
        if (!*p) return NULL;
        t->flags = NOT_READY | work;
    }
    t->end = p;
    *p = 0;
    return p + 1;
}
static char *read_until_text(XmlText *t, char *p, const char *last) {
    char *end = strstr(p, last);
    if (!end) return NULL;
    t->flags = memchr(p, '\r', (size_t)(end - p)) ? NOT_READY | LINE_ENDS : 0;
    t->text = p;
    t->end = end;
    *end = 0;
    return end + strlen(last);
}

static char *read_attributes(XmlDocument *d, Rooms *rooms, XmlElement *e, char *p, uint32_t work) {    // up to behind the > of the element
    for (XmlAttribute **to = &e->attributes;;) {
        while (is(*p, SPACE)) p++;
        if (!is(*p, STARTS_NAME)) break;
        XmlAttribute *a = take(rooms, &rooms->attributes);
        if (!a) return NULL;
        char *name = p, *end;
        while (is(*p, IN_NAME)) p++;
        end = p;
        while (is(*p, SPACE)) p++;
        if (*p++ != '=') return NULL;
        while (is(*p, SPACE)) p++;
        if (*p == '"') p = read_until(&a->value, p + 1, '"', ENDS_DOUBLE, work);
        else if (*p == '\'') p = read_until(&a->value, p + 1, '\'', ENDS_SINGLE, work);
        else return NULL;
        if (!p) return NULL;
        *end = 0;
        for (XmlAttribute *other = e->attributes; other; other = other->next) if (same(other->name.text, name)) return NULL;       // twice
        a->functions = g_attribute;
        a->name = (XmlText){ 0, name, end };
        a->next = NULL;
        a->pool = &d->attributes;
        *to = a;
        to = &a->next;
    }
    if (*p == '>') return p + 1;
    if (*p != '/' || p[1] != '>') return NULL;
    e->closed = 1;
    return p + 2;
}

// All of the text; the nodes hang on `top`
static bool read_nodes(XmlDocument *d, Rooms *rooms, XmlNode *top, char *p) {
    const uint32_t work = LINE_ENDS | (d->entities ? ENTITIES : 0);
    for (XmlNode *in = top, *n;;) {
        char *start = p;
        while (is(*p, SPACE)) p++;
        if (!*p) return in == top;
        if (*p != '<') {                         // a text (the spaces before it are part of it), up to the next <
            XmlTextNode *t = take(rooms, &rooms->texts);
            if (!t) return false;
            n = &t->node;
            *n = (XmlNode){ .functions = g_text, .document = d, .pool = &d->texts };
            t->is_cdata = 0;
            p = read_until(&n->value, start, '<', ENDS_TEXT, work);
            if (!p || !*p) return false;
            n->parent = in;
            if ((n->previous = in->last)) in->last->next = n; else in->first = n;
            in->last = n;
        } else p++;
        // behind a < now
        if (is(*p, STARTS_NAME)) {
            XmlElement *e = take(rooms, &rooms->elements);
            if (!e) return false;
            n = &e->node;
            *e = (XmlElement){ .node = { .functions = g_element, .document = d, .pool = &d->elements } };
            char *name = p;
            while (is(*p, IN_NAME)) p++;
            n->value = (XmlText){ 0, name, p };
            p = read_attributes(d, rooms, e, p, work);
            if (!p) return false;
            *n->value.end = 0;
            n->parent = in;
            if ((n->previous = in->last)) in->last->next = n; else in->first = n;
            in->last = n;
            if (!e->closed) in = n;
            continue;
        }
        if (*p == '/') {                         // the end of the element we are in
            const char *name = in->value.text;
            if (in == top) return false;
            for (p++; *name && *p == *name; p++) name++;
            if (*name || is(*p, IN_NAME)) return false;
            while (is(*p, SPACE)) p++;
            if (*p++ != '>') return false;
            in = in->parent;
            continue;
        }
        bool cdata = !strncmp(p, "![CDATA[", 8);
        if (cdata) {
            XmlTextNode *t = take(rooms, &rooms->texts);
            if (!t) return false;
            n = &t->node;
            *n = (XmlNode){ .functions = g_text, .document = d, .pool = &d->texts };
            t->is_cdata = 1;
            p = read_until_text(&n->value, p + 8, "]]>");
        } else {
            uintptr_t *kind = *p == '?' ? g_declaration : !strncmp(p, "!--", 3) ? g_comment : *p == '!' ? g_unknown : NULL;
            n = kind ? take(rooms, &rooms->others) : NULL;
            if (!n) return false;
            *n = (XmlNode){ .functions = kind, .document = d, .pool = &d->others };
            p = kind == g_declaration ? read_until_text(&n->value, p + 1, "?>") : kind == g_comment ? read_until_text(&n->value, p + 3, "-->") :
                                        read_until_text(&n->value, p + 1, ">");
        }
        if (!p) return false;
        n->parent = in;
        if ((n->previous = in->last)) in->last->next = n; else in->first = n;
        in->last = n;
    }
}

bool xml_read(XmlDocument *d, const char *text, size_t n) {
    if (!g_element || !text || !n || !*text || n > (64u << 20) || d->spaces || d->node.first || d->text) return false;
    char *copy = malloc(n + 1);
    if (!copy) return false;
    memcpy(copy, text, n);
    copy[n] = 0;
    char *p = copy;
    while (is(*p, SPACE)) p++;
    bool bom = !strncmp(p, "\xef\xbb\xbf", 3);
    if (bom) p += 3;
    // The nodes take two or three times the room of the text, in some twenty blocks
    size_t block = n / 8 < 2048 ? 2048 : n / 8 > (256 << 10) ? 256 << 10 : n / 8;
    Rooms rooms = { .block_size = block, .elements.each = sizeof(XmlElement), .attributes.each = sizeof(XmlAttribute),
                    .texts.each = sizeof(XmlTextNode), .others.each = sizeof(XmlNode) };
    XmlNode top = {0};
    if (!*p || !read_nodes(d, &rooms, &top, p) || !hand_over(&d->elements, &rooms.elements) || !hand_over(&d->attributes, &rooms.attributes) ||
        !hand_over(&d->texts, &rooms.texts) || !hand_over(&d->others, &rooms.others)) {
        drop_blocks(&rooms.elements); drop_blocks(&rooms.attributes); drop_blocks(&rooms.texts); drop_blocks(&rooms.others);
        free(copy);
        return false;
    }
    for (XmlNode *k = top.first; k; k = k->next) k->parent = &d->node;
    d->node.first = top.first;
    d->node.last = top.last;
    d->has_bom = bom;
    d->error = 0;
    d->error_1 = d->error_2 = NULL;
    d->text = copy;
    return true;
}

// ---- where all this is in the game --------------------------------------------------------------------------------------
typedef struct { uint32_t at, code[4]; void *fn; } Replaced;
static const Replaced g_replaced[] = {
    { 0xc04700u, { 0xe92d4c70u, 0xe28db010u, 0xe5906030u, 0xe3560000u }, (void *)xml_attribute },
    { 0xc028d8u, { 0xe92d4c70u, 0xe28db010u, 0xe5904018u, 0xe3540000u }, (void *)xml_child },
    { 0xc02a60u, { 0xe92d4c70u, 0xe28db010u, 0xe5904024u, 0xe3540000u }, (void *)xml_next },
};
#define MAKE_READY 0xc013d4u
static const uint32_t g_make_ready_code[5] = { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe59f6364u, 0xe1a04000u };
enum { DO_READ = 17 };                           // place of the function that reads a node of this kind: tells the tables apart
static const struct { uintptr_t **table; uint32_t at, reads; } g_tables[] = {
    { &g_text, 0x19d1c44u, 0xc02ff8u }, { &g_comment, 0x19d1a78u, 0xc033d4u }, { &g_declaration, 0x19d1ac8u, 0xc03700u },
    { &g_unknown, 0x19d1b18u, 0xc03a54u }, { &g_element, 0x19d1b68u, 0xc054a8u },
};
#define ATTRIBUTE_TABLE 0x19d1cf8u
#define ATTRIBUTE_FIRST 0xc087f8u

bool xml_apply(const SoModule *m) {
    bool ok = !memcmp((const void *)(m->base + MAKE_READY), g_make_ready_code, sizeof g_make_ready_code);
    for (int i = 0; i < 3; i++) ok = ok && !memcmp((const void *)(m->base + g_replaced[i].at), g_replaced[i].code, sizeof g_replaced[i].code);
    if (!ok) return false;
    g_make_ready = (const char *(*)(XmlText *))(m->base + MAKE_READY);
    for (int i = 0; i < 3; i++) so_hook_arm(m->base + g_replaced[i].at, g_replaced[i].fn);
    make_kinds();
    uintptr_t *attribute = (uintptr_t *)(m->base + ATTRIBUTE_TABLE);
    ok = attribute[0] == m->base + ATTRIBUTE_FIRST;
    for (size_t i = 0; i < sizeof g_tables / sizeof *g_tables; i++) ok = ok && ((uintptr_t *)(m->base + g_tables[i].at))[DO_READ] == m->base + g_tables[i].reads;
    if (!ok) { LOGW("patch", "documents are read the slow way: the library is not the one it was written for"); return true; }
    g_attribute = attribute;
    for (size_t i = 0; i < sizeof g_tables / sizeof *g_tables; i++) *g_tables[i].table = (uintptr_t *)(m->base + g_tables[i].at);
    return true;
}
