// The game's events, and when they are.
//
// All events there ever were are in the game's lists, with the dates they once had: the last one ended in January 2025. A date
// is a text there ("2023-12-06 14:01"), and one function turns every such text into a time (libscorpio 0xc8d238). Here that
// function is our own, and gives later times for some of them:
//   by the calendar     The game's last whole year, October 2023 to September 2024, comes again every year: Halloween in October,
//                       Christmas from the 6th of December, and so on, to the day.
//   one event, chosen   It begins at the moment it was chosen, and takes as long as it once did. When it is over, the calendar counts again.
//   none                The dates as they are: everything is over.
// The console's clock is left alone. So the jobs in a town go on as they should, whatever is chosen.
#include "events.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/settings.h"
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define DATE_OF 0xc8d238u                        // int32_t (const char *text, int32_t *also): "2023-12-06 14:01", as seconds since 1970
enum { DAY = 86400, CALENDAR = 0 };
typedef struct { int year, month, day; } Date;
typedef struct { const char *id, *name; Date from, to; } Event;             // from: when it began, at 14:01; to: its last day
static const Event g_events[] = {
    { "calendar",      "by the calendar",       { 0, 0, 0 },     { 0, 0, 0 } },
    { "xmas2023",      "Christmas",             { 2023, 12, 6 }, { 2024, 1, 10 } },
    { "newyears2024",  "New Year",              { 2024, 1, 17 }, { 2024, 1, 31 } },
    { "clown",         "Fears of a Clown",      { 2024, 2, 7 },  { 2024, 3, 13 } },
    { "burnsby",       "The Great Burnsby",     { 2024, 3, 20 }, { 2024, 4, 3 } },
    { "simpsanos",     "The Simpsanos",         { 2024, 4, 10 }, { 2024, 5, 15 } },
    { "charity",       "Charity Case",          { 2024, 5, 22 }, { 2024, 6, 5 } },
    { "summer",        "Summer",                { 2024, 6, 5 },  { 2024, 7, 17 } },
    { "maplebowl",     "Mayflower Maple Bowl",  { 2024, 7, 17 }, { 2024, 8, 7 } },
    { "bartfuture",    "A Bart Future",         { 2024, 8, 7 },  { 2024, 9, 18 } },
    { "theend",        "The End",               { 2024, 9, 26 }, { 2025, 1, 24 } },
    { "thoh34",        "Halloween",             { 2023, 10, 4 }, { 2023, 11, 15 } },
    { "coldturkey",    "Thanksgiving",          { 2023, 11, 15 }, { 2023, 11, 29 } },
    { "xmas2022",      "Christmas 2022",        { 2022, 12, 7 }, { 2023, 1, 11 } },
    { "thoh33",        "Halloween 2022",        { 2022, 10, 12 }, { 2022, 11, 16 } },
    { "none",          "none",                  { 0, 0, 0 },     { 0, 0, 0 } },
};
enum { EVENTS = sizeof g_events / sizeof *g_events, NONE = EVENTS - 1 };
static const Date YEAR_FROM = { 2023, 10, 2 }, YEAR_TO = { 2024, 9, 25 };    // the year that comes again

static int64_t seconds_of(Date d) { return bionic_days(d.year, (unsigned)d.month, (unsigned)d.day) * DAY; }

int events_count(void) { return EVENTS; }
const char *events_name(int i) { return i >= 0 && i < EVENTS ? g_events[i].name : ""; }
int events_chosen(void) {
    const char *id = settings_get("event", g_events[CALENDAR].id);
    for (int i = 0; i < EVENTS; i++) if (!strcmp(g_events[i].id, id)) return i;
    return CALENDAR;
}
void events_choose(int i) {
    if (i < 0 || i >= EVENTS) return;
    char since[24];
    snprintf(since, sizeof since, "%lld", (long long)(bionic_now_us() / 1000000));
    settings_set("event", g_events[i].id);
    settings_set("event-since", since);
}

// What this run does: dates from `from` up to `to` come `later` seconds later, or so many whole years
static struct { int64_t from, to, later; int years; const Event *event; } g_moved;

static void decide(void) {
    const int64_t now = bionic_now_us() / 1000000;
    const int chosen = events_chosen();
    memset(&g_moved, 0, sizeof g_moved);
    if (chosen == NONE) return;
    const Event *e = &g_events[chosen];
    if (chosen != CALENDAR) {
        long long since = 0;
        sscanf(settings_get("event-since", "0"), "%lld", &since);
        const int64_t begins = seconds_of(e->from) + 14 * 3600 + 60, takes = seconds_of(e->to) + 14 * 3600 - begins;
        if (now >= since && now < since + takes) {
            // Its own dates only: one begins an hour before, and some things of it are still there for a few days after its end
            g_moved.from = seconds_of(e->from) - DAY;
            g_moved.to = seconds_of(e->to) + 6 * DAY;
            g_moved.later = since - begins;
            g_moved.event = e;
            return;
        }
    }
    g_moved.from = seconds_of(YEAR_FROM);
    g_moved.to = seconds_of(YEAR_TO);
    for (Date d = YEAR_FROM; d.year++, seconds_of(d) <= now; ) g_moved.years++;
    for (int i = CALENDAR + 1; i < NONE; i++) {
        Date from = g_events[i].from, to = g_events[i].to;
        from.year += g_moved.years;
        to.year += g_moved.years;
        if (seconds_of(g_events[i].from) >= g_moved.from && seconds_of(g_events[i].to) < g_moved.to && now >= seconds_of(from) && now < seconds_of(to) + DAY) g_moved.event = &g_events[i];
    }
}
const char *events_now(void) { return g_moved.event ? g_moved.event->name : NULL; }

static int number(const char **s) {              // as %d of sscanf
    while (**s == ' ') ++*s;
    int n = 0;
    for (; **s >= '0' && **s <= '9'; ++*s) n = n * 10 + **s - '0';
    return n;
}
static unsigned g_dates;                         // so many were read
static int32_t date_of(const char *text, int32_t *also) {
    g_dates++;
    static const char between[6] = "-- ::";
    int f[6] = { 0 };                            // year, month, day, hour, minute, second
    for (int i = 0; i < 6; i++) {
        f[i] = number(&text);
        if (between[i] == ' ' ? *text != ' ' : *text != between[i]) break;
        text++;
    }
    int64_t t = -1;
    if (f[0] >= 1970 && f[1] >= 1 && f[1] <= 12) {
        const int64_t in_day = f[3] * 3600 + f[4] * 60 + f[5];
        t = bionic_days(f[0], (unsigned)f[1], (unsigned)f[2]) * DAY + in_day;
        if (t >= g_moved.from && t < g_moved.to) t = g_moved.years ? bionic_days(f[0] + g_moved.years, (unsigned)f[1], (unsigned)f[2]) * DAY + in_day : t + g_moved.later;
        if (t < 0 || t > INT32_MAX) t = -1;
    }
    if (also) *also = (int32_t)t;                // (the text as a local time was meant; on a phone it comes out the same as well)
    return (int32_t)t;
}

static void say(void) {
    if (g_moved.event) LOGI("events", "%s: %s is on", g_events[events_chosen()].name, g_moved.event->name);
    else LOGI("events", "%s: none is on now", g_events[events_chosen()].name);
}
void events_decide(void) { decide(); say(); LOGI("events", "decided again before the town; %u dates were read by then", g_dates); }

void events_apply(const SoModule *m) {
    static const uint32_t known[4] = { 0xe92d48f0u, 0xe28db010u, 0xe24dd040u, 0xe28d6010u };
    decide();
    if (!m || memcmp((const void *)(m->base + DATE_OF), known, sizeof known)) { LOGW("events", "no events: the library is not the one this was written for"); return; }
    so_hook_arm(m->base + DATE_OF, (void *)date_of);
    say();
}
