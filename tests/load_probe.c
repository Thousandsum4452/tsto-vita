// The game's three libraries on the PC bench: do they load and link, and is there a stand-in for everything they import?
// Then the dates of the events (src/game/events.c): our reader of them against the game's own, and what it moves. Run: tests/run_bench.sh
#include "../src/loader/so_loader.h"
#include "../src/loader/symbols.h"
#include "../src/core/log.h"
#include "../src/android/bionic.h"
#include "../src/core/settings.h"
#include "../src/game/events.h"
#include "../src/platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int32_t (*DateOf)(const char *text, int32_t *also);
enum { DATES = 60000 };
static struct { char text[24]; int32_t is; } g_dates[DATES];
static int choose(const char *name) { for (int i = 0; i < events_count(); i++) if (!strcmp(events_name(i), name)) { events_choose(i); return 1; } return 0; }
static int year_of(int64_t t) { int y = 1970; while (bionic_days(y + 1, 1, 1) * 86400 <= t) y++; return y; }

static int check_dates(const SoModule *m) {
    static const char *const odd[] = { "", "abc", "2023", "2023-12", "2023-12-06", "2023-12-06 14", " 2023-12-06 14:01", "2023-12-06  14:01", "2023-12-06 14:01:09",
        "2023-12-06T14:01", "2023/12/06 14:01", "2023-13-01 00:00", "0-0-0", "2023-12-06 14:01 ", "2023-1-6 4:1:9", "1969-12-31 23:59" };
    enum { ODD = sizeof odd / sizeof *odd };
    DateOf date_of = (DateOf)(m->base + 0xc8d238u);
    unsigned seed = 5;
    int wrong = 0, moved = 0;
    for (int i = 0; i < DATES; i++) {
        if (i < ODD) snprintf(g_dates[i].text, sizeof g_dates[i].text, "%s", odd[i]);
        else snprintf(g_dates[i].text, sizeof g_dates[i].text, i % 3 ? "%04d-%02d-%02d %02d:%02d" : "%04d-%02d-%02d %02d:%02d:%02d", 2012 + rand_r(&seed) % 25, 1 + rand_r(&seed) % 12,
                      1 + rand_r(&seed) % 28, rand_r(&seed) % 24, rand_r(&seed) % 60, rand_r(&seed) % 60);
        int32_t also = 7;
        g_dates[i].is = date_of(g_dates[i].text, &also);
        if (also != g_dates[i].is) { printf("the game reads \"%s\" as %d and %d\n", g_dates[i].text, g_dates[i].is, also); }
    }
    // ours in its place, with no event: the same answers
    if (!choose("none")) return 1;
    events_apply(m);
    for (int i = 0; i < DATES; i++) {
        int32_t also = 7, is = date_of(g_dates[i].text, &also);
        if (is == g_dates[i].is && also == is) continue;
        if (wrong++ < 10) printf("FAIL \"%s\" is %d for the game, %d for us\n", g_dates[i].text, g_dates[i].is, is);
    }
    // by the calendar: the last whole year comes again, to the day and the minute; nothing else moves
    choose("by the calendar");
    events_apply(NULL);
    const int64_t from = bionic_days(2023, 10, 2) * 86400, to = bionic_days(2024, 9, 25) * 86400, now = bionic_now_us() / 1000000;
    int32_t newest = 0;
    for (int i = ODD; i < DATES; i++) {
        const int32_t was = g_dates[i].is, is = date_of(g_dates[i].text, NULL);
        const bool in = was >= from && was < to;
        const int years = year_of(is) - year_of(was);
        const bool same_day = is - bionic_days(year_of(is), 1, 1) * 86400 - was + bionic_days(year_of(was), 1, 1) * 86400 <= 86400;
        if (in ? years < 1 || !same_day || is < was : is != was) if (wrong++ < 10) printf("FAIL \"%s\" was %d, is %d by the calendar\n", g_dates[i].text, was, is);
        if (in) { moved++; if (is > newest) newest = is; }
    }
    if (newest < now || newest > now + 400 * 86400) { wrong++; printf("FAIL the year that comes again ends at %d, now is %lld\n", newest, (long long)now); }
    // Christmas, chosen now: it begins now
    choose("Christmas");
    events_apply(NULL);
    const int32_t begins = date_of("2023-12-06 14:01", NULL), ends = date_of("2024-01-10 14:00", NULL);
    if (llabs((long long)begins - now) > 60 || ends - begins != bionic_days(2024, 1, 10) * 86400 + 14 * 3600 - bionic_days(2023, 12, 6) * 86400 - 14 * 3600 - 60 ||
        !events_now() || strcmp(events_now(), "Christmas")) { wrong++; printf("FAIL Christmas from %d to %d, now is %lld\n", begins, ends, (long long)now); }
    printf("dates: %d read as the game reads them, %d of them come again, %d wrong\n", DATES, moved, wrong);
    return wrong;
}

static void *slurp(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long l = ftell(f); fseek(f, 0, SEEK_SET);
    void *b = malloc((size_t)l); if (fread(b, 1, (size_t)l, f) != (size_t)l) { fclose(f); free(b); return NULL; }
    fclose(f); *n = (size_t)l; return b;
}

int main(int argc, char **argv) {
    const char *dir = argc > 1 ? argv[1] : ".";
    log_init(NULL);
    log_set_level(LOG_DEBUG);
    bionic_init();
    bionic_register_all();
    const char *libs[] = { "libc++_shared.so", "libNimble.so", "libscorpio-neon.so" };
    for (int i = 0; i < 3; i++) {
        char p[512]; size_t n; snprintf(p, sizeof p, "%s/%s", dir, libs[i]);
        void *b = slurp(p, &n); if (!b) { printf("cannot read %s\n", p); return 1; }
        if (!so_load(libs[i], b, n)) return 1;
    }
    for (SoModule *m = (SoModule *)so_modules(); m; m = m->next) if (!so_link(m)) return 1;
    void *f = so_symbol_any("JNI_OnLoad");
    char d[128]; printf("JNI_OnLoad at %s\n", f ? so_describe((uintptr_t)f, d, sizeof d) : "(none)");
    for (const SoModule *m = so_modules(); m; m = m->next) if (strstr(m->name, "scorpio") && check_dates(m)) return 1;
    printf("probe ok\n");
    return 0;
}
