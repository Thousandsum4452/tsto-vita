// CHECK_XML=FOLDER: is our reader of XML documents (src/game/xml.c) as good as the game's? Each file of the folder is read with both,
// and the two documents are compared node by node. Then the same with many copies of the smaller files in which something has been
// spoilt: ours may give up on any of them (the game's takes over then), but what it accepts must be the same.
#include "check_xml.h"
#include "../src/game/scripts.h"
#include "../src/game/xml.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef XmlDocument *(*Make)(XmlDocument *d, int entities, int spaces);
typedef void *(*Empty)(XmlDocument *d);
static Make g_make;
static Empty g_destroy;
static unsigned g_nodes, g_attributes;

static const char *differ(XmlNode *a, XmlNode *b) {      // NULL: they don't
    if (a->functions != b->functions) return "kind";
    if (a->parent && strcmp(xml_text(&a->value), xml_text(&b->value))) return "text";
    if (a->parent && xml_child(a->parent, NULL) && a->functions == xml_child(a->parent, NULL)->functions) {  // an element
        XmlElement *x = (XmlElement *)a, *y = (XmlElement *)b;
        XmlAttribute *p = x->attributes, *q = y->attributes;
        if (x->closed != y->closed) return "end";
        for (; p && q; p = p->next, q = q->next, g_attributes++) {
            if (p->functions != q->functions) return "kind of an attribute";
            if (strcmp(xml_text(&p->name), xml_text(&q->name)) || strcmp(xml_text(&p->value), xml_text(&q->value))) return "attribute";
        }
        if (p || q) return "number of attributes";
    }
    XmlNode *p = a->first, *q = b->first, *before = NULL;
    for (; p && q; before = p, p = p->next, q = q->next, g_nodes++) {
        if (p->parent != a || p->previous != before || (!p->next && a->last != p)) return "links";
        if (p->document != a->document) return "document";
        const char *what = differ(p, q);
        if (what) return what;
    }
    return p || q ? "number of nodes" : NULL;
}

enum { SAME, GAVE_UP, GAVE_UP_IN_VAIN, DIFFERENT };
static int check(const char *name, const char *text, size_t n, bool tell) {
    XmlDocument ours, game;
    g_make(&ours, 1, 0);
    g_make(&game, 1, 0);
    bool ok = xml_read(&ours, text, n);
    int error = scripts_read_slowly(&game, text, n), result = SAME;
    const char *what = !ok ? NULL : error ? "the game finds a mistake" : ours.has_bom != game.has_bom ? "byte order mark" : differ(&ours.node, &game.node);
    if (!ok) result = error ? GAVE_UP : GAVE_UP_IN_VAIN;
    else if (what) result = DIFFERENT;
    if (what || (tell && result == GAVE_UP_IN_VAIN)) printf("  %s: %s\n", name, what ? what : "ours gave up, the game's didn't");
    g_destroy(&ours);
    g_destroy(&game);
    return result;
}

int check_xml(const char *folder, uintptr_t base) {
    g_make = (Make)(base + 0xc05a20u);
    g_destroy = (Empty)(base + 0xc05b3cu);
    unsigned files = 0, whole[4] = {0}, spoilt[4] = {0};
    DIR *d = opendir(folder);
    if (!d) { printf("check_xml: no folder %s\n", folder); return 1; }
    srand(1);
    for (struct dirent *e; (e = readdir(d));) {
        char path[600];
        snprintf(path, sizeof path, "%s/%s", folder, e->d_name);
        FILE *f = strstr(e->d_name, ".xml") ? fopen(path, "rb") : NULL;
        if (!f) continue;
        fseek(f, 0, SEEK_END);
        size_t n = (size_t)ftell(f);
        rewind(f);
        char *text = malloc(n + 16);
        n = fread(text, 1, n, f);
        fclose(f);
        text[n] = 0;
        files++;
        whole[check(e->d_name, text, n, true)]++;
        static const char odd[] = "<>/=\"'&;!-[]?_:. \r\n\tax#0\x80\xff";
        for (int k = 0; k < (n < 4000 ? 40 : n < 40000 ? 6 : 0); k++) {
            char *copy = malloc(n + 16);
            memcpy(copy, text, n + 1);
            size_t m = n;
            for (int times = rand() % 3; times >= 0 && m > 2; times--) {
                size_t at = (size_t)rand() % m;
                char c = odd[(size_t)rand() % (sizeof odd - 1)];
                switch (rand() % 4) {
                    case 0: copy[at] = c; break;
                    case 1: memmove(copy + at + 1, copy + at, m - at + 1); copy[at] = c; m++; break;
                    case 2: memmove(copy + at, copy + at + 1, m - at); m--; break;
                    default: if (rand() % 4 == 0) { m = at + 1; copy[m] = 0; }
                }
            }
            int r = check(e->d_name, copy, m, false);
            spoilt[r]++;
            if (r == DIFFERENT) { FILE *bad = fopen("/tmp/check_xml_bad.xml", "wb"); if (bad) { fwrite(copy, 1, m, bad); fclose(bad); } }
            free(copy);
        }
        free(text);
    }
    closedir(d);
    printf("check_xml: %u files: %u the same, %u with a mistake in them, %u given up, %u DIFFERENT; spoilt ones: %u the same, %u with a mistake, %u given up, %u DIFFERENT; "
           "%u nodes, %u attributes compared\n", files, whole[SAME], whole[GAVE_UP], whole[GAVE_UP_IN_VAIN], whole[DIFFERENT],
           spoilt[SAME], spoilt[GAVE_UP], spoilt[GAVE_UP_IN_VAIN], spoilt[DIFFERENT], g_nodes, g_attributes);
    return whole[DIFFERENT] || spoilt[DIFFERENT] || whole[GAVE_UP_IN_VAIN];
}
