#include "settings.h"
#include "log.h"
#include "safely.h"
#include "../platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MOST = 48 };
static struct { char name[24], value[64]; } g_set[MOST];
static int g_n;

static void path_of(char *out, size_t n) { snprintf(out, n, "%s/settings.txt", plat_data_dir()); }

static void load(void) {                         // (settings are read and changed on the main thread only)
    static bool done;
    if (done) return;
    done = true;
    char path[300], line[128];
    path_of(path, sizeof path);
    FILE *f = safely_read(path);
    while (f && g_n < MOST && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        char *eq = strchr(line, '=');
        if (line[0] == '#' || !eq) continue;
        *eq = 0;
        snprintf(g_set[g_n].name, sizeof g_set[0].name, "%s", line);
        snprintf(g_set[g_n++].value, sizeof g_set[0].value, "%s", eq + 1);
    }
    if (f) fclose(f);
}

const char *settings_get(const char *name, const char *otherwise) {
    load();
    for (int i = 0; i < g_n; i++) if (!strcmp(g_set[i].name, name)) return g_set[i].value;
    return otherwise;
}
int settings_number(const char *name, int otherwise) {
    const char *v = settings_get(name, NULL);
    return v ? atoi(v) : otherwise;
}

void settings_set(const char *name, const char *value) {
    load();
    int i = 0;
    while (i < g_n && strcmp(g_set[i].name, name)) i++;
    if (i == MOST || (i < g_n && !strcmp(g_set[i].value, value))) return;
    if (i == g_n) snprintf(g_set[g_n++].name, sizeof g_set[0].name, "%s", name);
    snprintf(g_set[i].value, sizeof g_set[0].value, "%s", value);
    char path[300];
    path_of(path, sizeof path);
    Safely s;
    FILE *f = safely_begin(&s, path);
    if (!f) { LOGW("settings", "cannot write %s", path); return; }
    fprintf(f, "# TSTO Vita's settings (the START menu writes them)\n");
    for (i = 0; i < g_n; i++) fprintf(f, "%s=%s\n", g_set[i].name, g_set[i].value);
    if (!safely_end(&s)) LOGW("settings", "cannot write %s (memory card full?)", path);
}
void settings_set_number(const char *name, int value) {
    char v[16];
    snprintf(v, sizeof v, "%d", value);
    settings_set(name, v);
}
