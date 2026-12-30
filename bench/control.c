// The game played by remote control: whoever writes FILE (bench/control.sh) gives it lines with
//   tap X Y                          a finger, on the screen the game thinks of (BENCH_SIZE)
//   drag X Y X2 Y2
//   finger 0|1|2 ID X Y              down, move, up: for several fingers, or one that stays
//   tour                             the speed test of the START menu
//   back                             Android's Back button
//   hold MS up cross lx=0.5 ...      the Vita's buttons and sticks (src/game/pad.h: PadButton; lx ly rx ry)
//   spots                            what can be tapped now, and what the game's windows and camera are at, to the log
//   allparts                         every part of every mission is looked at once
//   faces                            the people of the missions whose picture isn't found
//   quest NAME                       what the game knows of a mission, by its name in the scripts
//   quests FILE                      all missions it has loaded, with their states
//   mission 0|1|2|3 NAME             shows it; starts it as in the game; starts it anyway; finishes its tasks (src/game/missions.h)
//   asleep SECONDS                   as if the console had been in standby for so long
//   low                              tells the game that memory is short, as Android does
//   start                            with MENU=1: opens the START menu; "hold" and "touch" are for it until it closes
//   touch X Y                        with MENU=1: a finger on a menu of the app, on the 960x544 screen
//   donuts N                         as the START menu gives them
//   wait MS | say TEXT | quit
//   shot PICTURE.ppm                 with GPU=1
//   holds                            with GUARD=1: who holds the memory, to run.out
//   part                             with bench/cost: another part begins here
// It is read and deleted when the lines before are done; then FILE.done says so.
#include "control.h"
#include "quests.h"
#include "../src/android/bionic.h"
#include "../src/content/album.h"
#include "../src/core/log.h"
#include "../src/game/pace.h"
#include "../src/gfx/show.h"
#include "../src/core/settings.h"
#include "../src/game/donuts.h"
#include "../src/game/game.h"
#include "../src/game/gameicons.h"
#include "../src/ui/player.h"
#include "../src/game/missions.h"
#include "../src/game/pad.h"
#include "../src/game/spots.h"
#include "../src/game/touch.h"
#include "../src/game/tour.h"
#include "../src/loader/so_loader.h"
#include "../src/platform/platform.h"
#ifdef BENCH_MENU
#include "../src/platform/vita/menu.h"
#include "../src/platform/vita/watch.h"
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
void gpu_want_picture(const char *path);
void guard_holds(void) __attribute__((weak));
extern int64_t bench_later_us;

uintptr_t scorpio_base(void) {
    for (const SoModule *m = so_modules(); m; m = m->next) if (strstr(m->name, "scorpio")) return m->base;
    return 0;
}

static void print_spots(void) {
    static Spot s[300];
    const int n = spots_find(s, 300);
    for (int i = 0; i < n; i++)
        LOGI("spot", "%d: list %d%s, %d,%d %dx%d %s (%s %x)", i, s[i].in_list, s[i].list ? " LIST" : "", s[i].x, s[i].y,
             s[i].w, s[i].h, spots_name(&s[i]), (*(const char ****)s[i].part)[-1][1], *(const uint32_t *)((const char *)s[i].part + 132));
    const uintptr_t b = scorpio_base();
    const char *menu = *(char **)(b + 0x1a459f0u), *lock = *(char **)(b + 0x1a4572cu), *view = *(char **)(b + 0x1a45728u), *camera = view ? *(char **)(view + 112) : NULL;
    LOGI("spot", "%d in all; menu %d, camera free %d, on %d, zoom %.3f", n, menu ? *(const int *)(menu + 8) : -99,
         lock ? ((int (*)(const char *, int, int))(b + 0xba9b1cu))(lock, 0, 0) : -99, camera ? camera[192] : -99, camera ? *(const float *)(camera + 128) : 0);
    const char *mover = *(char **)(b + 0x1a53ce4u);
    if (mover) LOGI("spot", "held: %p, new: %p", *(void **)(mover + 44), *(void **)(mover + 52));
    const PadView v = pad_view();
    LOGI("spot", "view %d: %d %d %d %d; %d tips: %s, %s, %s", v.what, v.x, v.y, v.w, v.h, v.tip_count, v.tip_count > 0 ? v.tips[0].text : "",
         v.tip_count > 1 ? v.tips[1].text : "", v.tip_count > 2 ? v.tips[2].text : "");
}

#include <unistd.h>
static bool is_heap(const char *q) {             // asks the system, which answers for an address that is none as well
    static int pipes[2];
    char w[188];
    if (!pipes[1] && pipe(pipes)) return false;
    return write(pipes[1], q, sizeof w) == sizeof w && read(pipes[0], w, sizeof w) == sizeof w;
}
// "tree": every part of the game's windows, with its own shift and where it is
static void print_tree(const char *container, int depth) {
    const uintptr_t b = scorpio_base();
    char *const *const *parts = container ? *(char *const *const *const *)(container + 176) : NULL;
    if (!parts || depth > 12) return;
    for (char *const *at = parts[0]; at != parts[1]; at++) {
        const char *p = *at;
        if (!p) continue;
        const Spot named = { .name = *(const uint32_t *)(p + 116) };
        const uint32_t kind = *(const uint32_t *)(p + 132);
        float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
        ((void (*)(const char *, float *))(b + 0x1303f38u))(p, m);
        LOGI("tree", "%*s%s kind %x%s%s%s %.0fx%.0f shift %.0f,%.0f at %.0f,%.0f (%s)", depth * 2, "", spots_name(&named), kind, p[161] ? "" : " invisible", p[162] ? " hidden" : "",
             p[165] ? "" : " asleep", kind == 8 || kind == 0x30 ? *(const float *)(p + 180) : 0, kind == 8 || kind == 0x30 ? *(const float *)(p + 184) : 0, *(const float *)(p + 16), *(const float *)(p + 32), m[3], m[7], (*(const char ****)p)[-1][1]);
        // what a button holds of its own: its pictures and texts
        if ((kind & 0x3ff) == 0x24) for (int k = 244; k <= 260; k += 4) {
            const char *q = *(char *const *)(p + k);
            const uintptr_t of = (uintptr_t)q > 0x10000 && !((uintptr_t)q & 3) && is_heap(q) ? *(const uintptr_t *)q : 0;
            if (of > b && of < b + 0x1b00000 && !(of & 3) && q != p && *(const uintptr_t *)(of - 4) > b && *(const uintptr_t *)(of - 4) < b + 0x1b00000)
                LOGI("tree", "%*s  +%d: %s kind %x vis %d act %d %.1fx%.1f shift %.1f,%.1f", depth * 2, "", k, (*(const char ****)q)[-1][1], *(const uint32_t *)(q + 132), q[161], q[165], *(const float *)(q + 180), *(const float *)(q + 184), *(const float *)(q + 16), *(const float *)(q + 32));
        }
        if (kind & 2) print_tree(p, depth + 1);
        if ((kind & 0x44) == 0x44 && *(char *const *)(p + 264)) print_tree(*(char *const *)(p + 264), depth + 1);                 // (what is in a list)
    }
}

static PadState g_pad;
static bool g_part;
static const char *g_path;
static struct { uint64_t until; int x, y; } g_touch;
static void read_pad(char *words) {
    static const char *const names[PAD_BUTTONS] = { "up", "right", "down", "left", "cross", "circle", "square", "triangle", "l", "r", "select", "start" };
    g_pad = (PadState){ 0 };
    for (char *w = strtok(words, " \n"); w; w = strtok(NULL, " \n")) {
        for (int b = 0; b < PAD_BUTTONS; b++) if (!strcmp(w, names[b])) g_pad.held |= 1u << b;
        sscanf(w, "lx=%f", &g_pad.left_x);
        sscanf(w, "ly=%f", &g_pad.left_y);
        sscanf(w, "rx=%f", &g_pad.right_x);
        sscanf(w, "ry=%f", &g_pad.right_y);
    }
}

static bool next_line(const char *path) {
    static FILE *in;
    static uint64_t until;
    static int step, x, y, x2, y2;               // a touch that goes on: 1 to 12 frames
    uint64_t now = plat_ms();
    if (quests_plays()) return true;
    if (step) {
        int k = step++;
        if (k < 12) { if (x2 != x || y2 != y) game_touch(1, 0, x + (x2 - x) * k / 11, y + (y2 - y) * k / 11); return true; }
        game_touch(2, 0, x2, y2);
        step = 0;
        return true;
    }
    if (now < until) return true;
    g_pad = (PadState){ 0 };
    char line[300], word[200];
    if (!in) {
        if (!(in = fopen(path, "r"))) { plat_sleep_ms(8); return true; }
        remove(path);
    }
    if (!fgets(line, sizeof line, in)) {
        fclose(in);
        in = NULL;
        snprintf(line, sizeof line, "%s.done", path);
        FILE *f = fopen(line, "w");
        if (f) fclose(f);
        return true;
    }
    int ms, at;
    if (!strncmp(line, "quit", 4)) return false;
    if (sscanf(line, "hold %d %n", &ms, &at) == 1) { read_pad(line + at); until = now + (uint64_t)ms; return true; }
    if (sscanf(line, "wait %d", &ms) == 1) until = now + (uint64_t)ms;
    else if (sscanf(line, "drag %d %d %d %d", &x, &y, &x2, &y2) == 4) { game_touch(0, 0, x, y); step = 1; }
    else if (sscanf(line, "tap %d %d", &x, &y) == 2) { x2 = x; y2 = y; LOGI("bench", "tap %d %d", x, y); game_touch(0, 0, x, y); step = 8; }
    else if (sscanf(line, "finger %d %d %d %d", &ms, &x2, &x, &y) == 4) { game_touch(ms, x2, x, y); until = now + 30; }
    else if (!strncmp(line, "tour", 4)) tour_start();
    else if (!strncmp(line, "back", 4)) game_back();
    else if (sscanf(line, "donuts %d", &ms) == 1) donuts_give(ms);
    else if (!strncmp(line, "low", 3)) game_memory_is_low();
    else if (sscanf(line, "asleep %d", &ms) == 1) bench_later_us += (int64_t)ms * 1000000;
    else if (!strncmp(line, "spots", 5)) print_spots();
    else if (!strncmp(line, "calm", 4)) quests_calm();
    else if (!strncmp(line, "signs", 5)) quests_signs();
    else if (!strncmp(line, "playall ", 8)) { char out[200]; if (sscanf(line + 8, "%199s %199s", word, out) == 2) quests_play(word, out); }
    else if (sscanf(line, "quests %199s", word) == 1) quests_list(word);
    else if (sscanf(line, "queststate %199s %d %d", word, &ms, &x) == 3) quest_force(word, ms, x);
    else if (!strncmp(line, "fix", 3)) {                                        // what the card of "Fix missions" does
        char text[80];
        const int stuck = missions_stuck(), fixed = missions_fix(), waiting = missions_waiting(text, sizeof text);
        LOGI("bench", "stuck %d, fixed %d, then stuck %d, waiting %d: %s", stuck, fixed, missions_stuck(), waiting, text);
    }
    else if (sscanf(line, "doable %199s", word) == 1) quests_doable(word);
    else if (sscanf(line, "quest %199s", word) == 1) quest_show(word);
    else if (sscanf(line, "mission %d %199s", &ms, word) == 2) {
        int who, which, part;
        PartLook look;
        if (!missions_open() || !missions_where(word, &who, &which, &part)) LOGI("bench", "no mission %s", word);
        else {
            LOGI("bench", "mission: %d", ms == 1 ? missions_start(who, which, part, START_FAIR) : ms == 2 ? missions_start(who, which, part, START_ANYWAY) : ms == 3 ? missions_finish(who, which, part, -1) : -1);
            missions_look(who, which, part, &look);
            char title[80], one[80];
            missions_title(who, which, title, sizeof title);
            missions_part(who, which, part, one, sizeof one);
            LOGI("bench", "'%s' part %d of %d '%s': state %d, done %d times, %d missing, %d tasks left%s", title, part + 1, missions_parts(who, which), one, look.state, look.times, look.missing, look.tasks_left, look.speaks ? ", talk" : "");
            for (int i = 0; i < look.n; i++) LOGI("bench", "   %s %s: %s", look.line[i].kind == LINE_NEED ? "needs" : "task", look.line[i].state == LINE_OK ? "ok" : look.line[i].state == LINE_ANY ? "any job" : "missing", look.line[i].text);
        }
    }
    else if (!strncmp(line, "faces", 5) && missions_open()) {                // which of the people have a picture
        static uint32_t tile[UI_TILE_W * UI_TILE_H];
        int none = 0;
        const uint64_t t0 = plat_ms();
        for (int i = MISSIONS_PEOPLE; i < missions_people(); i++) if (!gameicons_face(missions_face(i), tile)) { none++; const char *f = missions_face(i); LOGI("bench", "no face: %s (%s)", missions_person(i), f ? f : "no name"); }
        LOGI("bench", "%d of %d people have no face; %u ms", none, missions_people() - MISSIONS_PEOPLE, (unsigned)(plat_ms() - t0));
    }
    else if (!strncmp(line, "allparts", 8) && missions_open()) {              // every part of every mission, as the menu shows it
        PartLook look;
        char text[80];
        int n = 0, any = 0, missing = 0;
        const uint64_t t0 = plat_ms();
        for (int who = MISSIONS_ALL; who <= MISSIONS_HIDDEN; who += MISSIONS_HIDDEN - MISSIONS_ALL) for (int m = 0; m < missions_of(who); m++) for (int p = 0; p < missions_parts(who, m); p++) {
            missions_title(who, m, text, sizeof text);
            missions_part(who, m, p, text, sizeof text);
            missions_look(who, m, p, &look);
            n++;
            missing += look.missing > 0;
            for (int i = 0; i < look.n; i++) if (look.line[i].state == LINE_ANY) { any++; LOGI("bench", "any job: %s, %s", missions_name(who, m, p), look.line[i].text); }
        }
        LOGI("bench", "all %d parts looked at in %u ms; %d lack something, %d tasks take any job", n, (unsigned)(plat_ms() - t0), missing, any);
    }
    else if (!strncmp(line, "part", 4)) g_part = true;
    else if (!strncmp(line, "tree", 4)) { const char *w = *(char **)(scorpio_base() + 0x1a459f4u); if (w) print_tree(*(char **)(w + 688), 0); }
    else if (sscanf(line, "touch %d %d", &x, &y) == 2) { g_touch.until = now + 150; g_touch.x = x; g_touch.y = y; until = now + 200; }
#ifdef BENCH_MENU
    else if (!strncmp(line, "start", 5)) { show_stops(); pace_split(false); watch_pause(true); LOGI("bench", "the START menu says %d", (int)menu_pause(false)); watch_pause(false); game_settings("after the menu"); }
#endif
#ifdef REAL_GL
    else if (!strncmp(line, "smoothcount", 11)) {
        const ShowCount c = show_count();
        LOGI("show", "%u pictures of the map for %u frames of the game; %u were drawn as usual, the last one: %s; the game waited %u ms", c.shown, c.frames, c.direct, c.why ? c.why : "-", c.waited_ms);
    }
    else if (sscanf(line, "always %d", &ms) == 1) { extern bool g_gpu_always; g_gpu_always = ms != 0; }
    else if (sscanf(line, "smooth %d", &ms) == 1) settings_set_number("smooth-map", ms);
    else if (sscanf(line, "shot %199s", word) == 1) { gpu_want_picture(word); until = now + 2500; }
#endif
    else if (!strncmp(line, "holds", 5) && guard_holds) guard_holds();
    else if (!strncmp(line, "album", 5)) { const AlbumCount a = album_count(); LOGI("bench", "album: %d pictures in %d pages, %d in memory (room %d); read %u pages in %u ms, unpacked %u", a.pictures, a.pages, a.in_memory, a.room, a.fetched, a.ms, a.read); }
    else if (!strncmp(line, "pages", 5)) { const HeapPages h = heap_pages(); LOGI("bench", "small blocks: %u KB of pages, %u KB of them empty, %u KB in use", h.pages_kb, h.empty_kb, h.in_use_kb); }
    else if (sscanf(line, "say %199[^\n]", word) == 1) LOGI("bench", "%s", word);
    return true;
}

bool control_part(void) { const bool now = g_part; g_part = false; return now; }
void control_menu(void) { if (!g_path) g_path = getenv("BENCH_CONTROL"); if (g_path) next_line(g_path); }
PadState control_pad(void) { return g_pad; }
bool control_touch(int *x, int *y) { *x = g_touch.x; *y = g_touch.y; return plat_ms() < g_touch.until; }

bool control(const char *path) {
    const bool go_on = next_line(g_path = path);
    bionic_notice_sleep();
    pad_frame(&g_pad);
    touch_deliver();
    return go_on;
}
