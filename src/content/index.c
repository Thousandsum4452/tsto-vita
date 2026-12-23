// Reading EA's content index (see index.h). The XML is searched for the few elements needed; no full parser.
#include "index.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define GAME_INDEX "DLCIndex-v4_69"              // the game is 4.69.5

// The value of name="..." inside [from, end); "" if it isn't there
static void attr(const char *from, const char *end, const char *name, char *out, size_t n) {
    out[0] = 0;
    size_t len = strlen(name);
    for (const char *p = from; (p = strstr(p, name)) && p < end; p += len) {
        bool whole = p[-1] == ' ' || p[-1] == '\t' || p[-1] == '\n' || p[-1] == '\r';
        if (!whole || p[len] != '=' || p[len + 1] != '"') continue;
        const char *v = p + len + 2, *e = v;
        while (e < end && *e != '"') e++;
        snprintf(out, n, "%.*s", (int)(e - v), v);
        return;
    }
}

// The val="..." of the first <element .../> inside [from, end)
static void child(const char *from, const char *end, const char *element, char *out, size_t n) {
    out[0] = 0;
    char open[40];
    int len = snprintf(open, sizeof open, "<%s ", element);
    const char *p = strstr(from, open);
    if (!p || p >= end) return;
    const char *close = strchr(p, '>');
    if (close && close < end) attr(p + len - 1, close, "val", out, n);
}

static bool one_of(const char *s, const char *const *list) {
    for (; *list; list++) if (!strcasecmp(s, *list)) return true;
    return false;
}

// "GROUP:NAME.zip" -> "GROUP/NAME"; false for anything that is not a plain package name
static bool package_name(char *file) {
    char *colon = strchr(file, ':'), *dot = strrchr(file, '.');
    if (!colon || !dot || strcasecmp(dot, ".zip") || strstr(file, "..") || strchr(file, '/')) return false;
    *colon = '/';
    *dot = 0;
    return colon > file && colon + 1 < dot && !strchr(colon, ':');
}

bool index_pick(const char *master_xml, char *out, size_t n) {
    for (const char *p = master_xml; (p = strstr(p, "<IndexFile ")); p++) {
        const char *end = strchr(p, '>');
        if (!end) break;
        char name[160];
        attr(p, end, "index", name, sizeof name);
        const char *file = strrchr(name, ':');
        file = file ? file + 1 : name;
        if (strncmp(file, GAME_INDEX, strlen(GAME_INDEX)) || strchr(file, '/')) continue;
        snprintf(out, n, "dlc/%s", file);
        return true;                              // the newest comes first
    }
    return false;
}

static int by_name(const void *a, const void *b) {
    return strcmp(((const IndexPackage *)a)->rel, ((const IndexPackage *)b)->rel);
}

int index_packages(const char *xml, IndexPackage **list) {
    static const char *const platforms[] = { "all", "android", NULL };
    static const char *const sizes[] = { "all", "iphone", "25", "wav", NULL };
    static const char *const languages[] = { "all", "en", "", NULL };
    IndexPackage *l = NULL;
    int n = 0, cap = 0;
    for (const char *p = xml; (p = strstr(p, "<Package ")); ) {
        const char *tag_end = strchr(p, '>'), *end = strstr(p, "</Package>");
        if (!tag_end || !end) break;
        char platform[24], tier[24], unzip[8], file[160], language[24], crc[16], kb[16];
        attr(p, tag_end, "platform", platform, sizeof platform);
        attr(p, tag_end, "tier", tier, sizeof tier);
        attr(p, tag_end, "unzip", unzip, sizeof unzip);
        child(tag_end, end, "Language", language, sizeof language);
        bool ours = one_of(platform, platforms) && one_of(tier, sizes) && one_of(language, languages);
        if (ours) child(tag_end, end, "FileName", file, sizeof file);
        if (ours && package_name(file) && strlen(file) < sizeof l->rel) {
            child(tag_end, end, "IndexFileCRC", crc, sizeof crc);
            child(tag_end, end, "UncompressedFileSize", kb, sizeof kb);
            if (n == cap) {
                cap = cap ? cap * 2 : 1024;
                IndexPackage *more = realloc(l, (size_t)cap * sizeof *l);
                if (!more) break;
                l = more;
            }
            IndexPackage *k = &l[n++];
            snprintf(k->rel, sizeof k->rel, "%s", file);
            k->crc = (uint32_t)strtoul(crc, NULL, 10);
            k->unpacked_kb = (uint32_t)strtoul(kb, NULL, 10);
            k->unzip = !strcasecmp(unzip, "true");
        }
        p = end;
    }
    // Sorted, and each once: the packages of the first start are in the index a second time
    if (n) qsort(l, (size_t)n, sizeof *l, by_name);
    int out = 0;
    for (int i = 0; i < n; i++) if (!out || strcmp(l[out - 1].rel, l[i].rel)) l[out++] = l[i];
    *list = l;
    return out;
}
