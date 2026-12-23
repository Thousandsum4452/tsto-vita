// The game's script files (XML), read once in place of again and again.
//
// A building or a job is asked for one at a time, and for each the game reads the whole file it is in: finds it in its package,
// unpacks it, makes an XML document of it (tinyxml2), takes one element out and throws the rest away. On the way to a town it asks for
// 14,000 documents; half of them are not there, and one in four of the others was read just before.
//
// Here a document that has been read stays for the rest of the frame (nearly all of the loading is in a few very long frames), and
// the next one who wants that file gets its elements lent: the first and the last child of his own document are those of ours. The
// game only reads in them. A lent element says itself whose it is (tinyxml2 keeps the document in every node), and the three places
// that empty a document give it back first.
// (Not longer than for a frame: packages can come in, with newer versions of a file. Keeping all until the town is open was
// tried: 30 MB of text, for half of the others.)
#include "scripts.h"
#include "xml.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../server/town.h"
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { uint32_t name, folder; } FileName;                          // numbers the game gives to texts (0x12dc014)

typedef struct Kept {
    XmlDocument doc;                             // first: a lent element points here
    FileName name;
    const void *from;
    size_t size;
    int lent;                                    // to so many documents now
    bool old;                                    // of an earlier frame: goes when nobody has it any more
    struct Kept *next, *next_in_row;             // in the order they came; those with the same place for their name
} Kept;
enum { MOST_TEXT = 2 << 20 };                    // of text kept; its elements take some three times as much (more didn't help)
static Kept *g_kept, **g_end = &g_kept;
static Kept *g_rows[1024];
static Kept **row_of(const FileName *n) { return &g_rows[(n->name * 31 + n->folder) % (sizeof g_rows / sizeof *g_rows)]; }
static size_t g_kept_text;

static pthread_t g_main;
static bool g_on;
static struct { unsigned read, again; } g_count;

typedef int (*ReadScript)(XmlDocument *d, void *from, const FileName *name, const char *begin, int what);
typedef XmlDocument *(*Make)(XmlDocument *d, int entities, int spaces);
typedef void *(*Empty)(XmlDocument *d);
typedef int (*Parse)(XmlDocument *d, const char *text, size_t n);
static ReadScript g_read;
static Make g_make;
static Empty g_destroy, g_clear;
static Parse g_parse;

static void drop(Kept **at) {
    Kept *k = *at, **row = row_of(&k->name);
    while (*row != k) row = &(*row)->next_in_row;
    *row = k->next_in_row;
    *at = k->next;
    if (!k->next) g_end = at;
    g_kept_text -= k->size;
    k->doc.node.first = k->doc.node.last = NULL; // no need to take it apart node by node: they are in blocks that go as a whole
    g_destroy(&k->doc);
    free(k);
}

static void give_back(XmlDocument *d) {
    if (!d->node.first || d->node.first->document == d) return;              // its own, or none
    Kept *k = (Kept *)(void *)d->node.first->document;
    d->node.first = d->node.last = NULL;
    if (--k->lent || !k->old) return;
    for (Kept **at = &g_kept; *at; at = &(*at)->next) if (*at == k) { drop(at); return; }
}
static void *destroy(XmlDocument *d) { give_back(d); return g_destroy(d); }
static void *clear(XmlDocument *d) { give_back(d); return g_clear(d); }
static int parse(XmlDocument *d, const char *text, size_t n) {
    give_back(d);
    if (d->node.first || d->text) g_clear(d);
    return xml_read(d, text, n == (size_t)-1 && text ? strlen(text) : n) ? 0 : g_parse(d, text, n);
}

int scripts_read_slowly(XmlDocument *d, const char *text, size_t n) { return g_parse(d, text, n); }

// The game has a store of open documents of its own (0xc965f0), for what many ask: the values with a name, and the quests. It should close
// the oldest when it holds more than 2 MB of text. But what it adds up is the answer of this function, and that is 1 for "read": so it
// never closed one, and at the end of the loading it held 500 of them, with their elements 40 MB. It gets the size for an answer.
static uintptr_t g_store_asks;                   // where its call of this function comes back to

static int lend(Kept *k, XmlDocument *d, bool for_store) {
    g_clear(d);
    d->node.first = k->doc.node.first;
    d->node.last = k->doc.node.last;
    k->lent++;
    return for_store ? (int)k->size : 1;
}

static int read_script(XmlDocument *d, void *from, const FileName *name, const char *begin, int what) {
    const bool for_store = (uintptr_t)__builtin_return_address(0) == g_store_asks;
    if (begin || !g_on || !pthread_equal(pthread_self(), g_main)) return g_read(d, from, name, begin, what);
    give_back(d);
    for (Kept *k = *row_of(name); k; k = k->next_in_row) {
        if (k->old || k->from != from || k->name.name != name->name || k->name.folder != name->folder) continue;
        g_count.again++;
        return lend(k, d, for_store);
    }
    Kept *k = calloc(1, sizeof *k);
    if (!k) return g_read(d, from, name, begin, what);
    g_make(&k->doc, 1, 0);                       // (as all of the game's documents are made)
    int ok = g_read(&k->doc, from, name, begin, what);
    g_count.read++;
    if (!ok || !k->doc.node.first) {             // not there (most often), or not in order: then once more as it always was
        bool missing = !ok && !k->doc.node.first && !k->doc.error;
        g_destroy(&k->doc);
        free(k);
        if (missing) return 0;
        return g_read(d, from, name, begin, what);
    }
    k->name = *name;
    k->from = from;
    k->size = bionic_block_size(k->doc.text) + 1;                            // (cut up into its pieces by now: no strlen)
    *g_end = k;
    g_end = &k->next;
    k->next_in_row = *row_of(name);
    *row_of(name) = k;
    g_kept_text += k->size;
    int answer = lend(k, d, for_store);
    for (Kept **at = &g_kept; *at && g_kept_text > MOST_TEXT;) if ((*at)->lent) at = &(*at)->next; else drop(at);    // the oldest go first
    return answer;
}

void scripts_new_frame(void) {
    static bool told;
    g_main = pthread_self();
    g_on = g_read != NULL;
    for (Kept **at = &g_kept; *at;) if ((*at)->lent) { (*at)->old = true; at = &(*at)->next; } else drop(at);
    if (!told && town_saves()) { told = true; LOGI("script", "%u scripts read, %u times one that was there already", g_count.read, g_count.again); }
}

// Where these functions are, and how they begin
#define READ 0xce74c8u
#define MAKE 0xc05a20u
#define DESTROY 0xc05b3cu
#define CLEAR 0xc05dd4u
#define PARSE 0xc06a08u
#define STORE 0xc966bcu                          // (the call in the store, then what it does with the answer)
static const struct { uint32_t at, code[4]; } g_places[] = {
    { READ, { 0xe92d4ff0u, 0xe28db01cu, 0xe24dd01cu, 0xe1a09000u } },
    { MAKE, { 0xe92d48f0u, 0xe28db010u, 0xe59f40f8u, 0xe3a03000u } },
    { DESTROY, { 0xe92d48f0u, 0xe28db010u, 0xe1a04000u, 0xe59f0270u } },
    { CLEAR, { 0xe92d48f0u, 0xe28db010u, 0xe5905018u, 0xe1a04000u } },
    { PARSE, { 0xe92d4bf0u, 0xe28db018u, 0xed2d8b04u, 0xe5907018u } },
    { STORE, { 0xeb014381u, 0xe3500000u, 0x0a000027u, 0xe1a04000u } },
};

void scripts_apply(const SoModule *m) {
    if (!m) return;
    for (size_t i = 0; i < sizeof g_places / sizeof *g_places; i++)
        if (memcmp((const void *)(m->base + g_places[i].at), g_places[i].code, sizeof g_places[i].code)) {
            LOGW("patch", "scripts are read again each time: the library is not the one it was written for (%#x)", (unsigned)g_places[i].at);
            return;
        }
    g_store_asks = m->base + STORE + 4;
    g_make = (Make)(m->base + MAKE);
    g_destroy = (Empty)so_hook_keep(m->base + DESTROY, (void *)destroy);
    g_clear = (Empty)so_hook_keep(m->base + CLEAR, (void *)clear);
    g_parse = (Parse)so_hook_keep(m->base + PARSE, (void *)parse);
    if (g_destroy && g_clear && g_parse) g_read = (ReadScript)so_hook_keep(m->base + READ, (void *)read_script);
    if (g_read) LOGI("patch", "a script is read once a frame at most");
}
