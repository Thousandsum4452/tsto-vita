// The bench run: the whole game start on 32-bit ARM Linux under qemu-arm, without a screen.
//   run_game LIB_DIR [FRAMES]      (data folder: $TSTO_BENCH_DIR; settings text: <data>/init-meta.txt)
//   run_game setup [FRAMES]        the Vita's way: set up from <data>/game.apk first, then run
// Prints what the graphics saw every 60 frames. The log is <data>/log.txt (TSTO_LOG=debug for more).
// Built with -DREAL_GL the graphics are the real vitaGL on a stand-in for the Vita's chip (bench/gpu), otherwise
// functions that accept everything (src/platform/bench/fake_gl.c).
// Environment: TSTO_GAME_LOG=1 the game's own log lines; BENCH_PLAY=seconds plays by itself (see play());
// BENCH_TAPS="frame:x:y,..." taps on the game's screen; BENCH_RF=1 checks the receiveFile guard (patches.c);
// BENCH_TOWN="Town 1:20": chooses that town 20 seconds after the start, as the user would on the Vita (menu.c).
// BENCH_NO_PACKAGES=1 (see main). BENCH_SIZE=720x408: the size the game draws at (the "Buttons" setting; 960x544).
#include "../src/core/settings.h"
#include "../src/game/pace.h"
#include "../src/gfx/show.h"
#include "../src/android/readfile.h"
#include "../src/game/gameicons.h"
#include "../src/content/ready.h"
#include "check_order.h"
#include "check_xml.h"
#include "control.h"
#include "where.h"
#include "../src/android/bionic.h"
#include "../src/core/log.h"
#include "../src/core/work.h"
#include "../src/game/game.h"
#include "../src/gfx/shaders.h"
#include "../src/loader/so_loader.h"
#include "../src/jni/java_side.h"
#include "../src/platform/platform.h"
#include "../src/platform/bench/fake.h"
#include "gpu/bench_gl.h"
#include "../src/gfx/gl_vita.h"
#ifdef BENCH_MENU
#include "../src/platform/vita/menu.h"
#include "../src/platform/vita/screen.h"
#include "../src/platform/vita/watch.h"
#include "../src/ui/overlay.h"
#include "../src/ui/player.h"
#endif
#include "objects.h"
#include "../src/setup/setup.h"
#include "../src/content/packages.h"
#include "../src/server/server.h"
#include "../src/server/town.h"
#include "../src/server/towns.h"
#include <dlfcn.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

extern const SymEntry g_gl_syms[], g_al_syms[];
#ifndef REAL_GL
extern const SymEntry g_gl_bench_syms[];
#endif

static void report(int frame, uint64_t took) {
    char s[300];
#ifdef REAL_GL
    bench_gl_report(s, sizeof s);
#else
    snprintf(s, sizeof s, "draws %lu, clears %lu, programs %lu, textures %lu (%lu Kpx)", g_fake_gl.draws, g_fake_gl.clears,
             g_fake_gl.programs, g_fake_gl.textures, g_fake_gl.tex_pixels / 1000);
#endif
    const struct mallinfo2 m = mallinfo2();
    static size_t most;                          // (the Vita's heap has 240 MB)
    if (m.arena + m.hblkhd > most) most = m.arena + m.hblkhd;
    printf("frame %d (%llu ms): %s, sounds %lu, kernel objects %d, heap %u MB in use, %u MB at most\n", frame, (unsigned long long)took, s, g_fake_al.plays,
           bench_objects(), (unsigned)((m.uordblks + m.hblkhd) >> 20), (unsigned)(most >> 20));
    fflush(stdout);
}

// How much stack the main thread needs (4 MB on the Vita, sceUserMainThreadStackSize): the unused part gets a pattern,
// and what is left of the pattern was never touched.
enum { STACK_LOOKED_AT = 4 << 20 };
static char *g_stack_top;
__attribute__((noinline)) static void stack_fill(void) {
    g_stack_top = __builtin_frame_address(0);
    for (volatile uint32_t *p = (uint32_t *)(g_stack_top - STACK_LOOKED_AT), *end = (uint32_t *)(g_stack_top - 256); p < end; p++) *p = 0x57ac57acu;
}
static void stack_report(const char *when) {
    const uint32_t *p = (const uint32_t *)(g_stack_top - STACK_LOOKED_AT);
    while (*p == 0x57ac57acu) p++;
    printf("the main thread has used %u KB of stack %s\n", (unsigned)(g_stack_top - (const char *)p) >> 10, when);
}

static char *read_text(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    char *s = calloc(1, (size_t)n + 1);
    if (fread(s, 1, (size_t)n, f) != (size_t)n) { free(s); s = NULL; }
    fclose(f);
    return s;
}

#ifndef REAL_GL                                   // without graphics nothing is joined and nothing kept (src/gfx/batch.c)
#include "../src/gfx/batch.h"
void batch_keep(bool on) { (void)on; }
void batch_aside(bool on) { (void)on; }
void batch_squeezed(bool on) { (void)on; }
bool gl_squeezes(void) { return false; }
bool gl_is_squeezed(unsigned texture) { (void)texture; return false; }
bool batch_is_kept(void) { return false; }
const char *batch_why_not_kept(void) { return "no graphics"; }
void batch_show_again(const float to[16]) { (void)to; }
bool batch_is_written(void) { return false; }
void batch_seen_from(const float at[16]) { (void)at; }
#endif
int bench_width = 960, bench_height = 544;      // the screen the game thinks of (BENCH_SIZE)
int bench_real_width, bench_real_height;         // and its picture (BENCH_PICTURE); 0: the same

extern int64_t bench_later_us;
static bool stop(const char *what, float f, void *u) { (void)what; (void)f; (void)u; return false; }

// Plays: taps the middle of the screen every two seconds until the town has been saved for the first time (the title,
// the first dialogues), then three times a second anywhere, for the given time. false: that time is over.
static struct { int x, y, held; } g_play;       // its finger; held: for so many frames
static void play_lift(void) { if (g_play.held) game_touch(2, 0, g_play.x, g_play.y); g_play.held = 0; }
static bool play(int seconds) {
    static uint64_t opened, next;
    static unsigned seed = 1;
    uint64_t now = plat_ms();
    if (!opened && getenv("BENCH_TOWN") && !town_saves()) return true;       // (the title is tapped away by game_goes_on())
    if (!opened && town_saves()) { opened = now; LOGI("bench", "the town is open: tapping anywhere for %d s", seconds); }
    if (opened && now - opened > (uint64_t)seconds * 1000) return false;
    if (g_play.held && ++g_play.held > 4) {      // a tap lasts four frames
        play_lift();
        next = now + (opened ? 300 : 2000);
    } else if (!g_play.held && now >= next) {
        g_play.x = opened ? (int)(rand_r(&seed) % (unsigned)bench_width) : bench_width / 2;
        g_play.y = opened ? (int)(rand_r(&seed) % (unsigned)bench_height) : bench_height / 2;
        game_touch(0, 0, g_play.x, g_play.y);
        g_play.held = 1;
    }
    return true;
}

static int no_window(void) { return 0; }

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "usage: run_game LIB_DIR [FRAMES]\n"); return 2; }
    stack_fill();
    printf("main is at %p\n", (void *)(uintptr_t)main);       // bench/cost/report.py
    printf("strlen is at %p\n", dlsym(RTLD_DEFAULT, "strlen"));               // (where the C library is, for bench/cost/report.py)
    int frames = argc > 2 ? atoi(argv[2]) : 120;
    char path[512];
    mkdir(plat_data_dir(), 0777);
    snprintf(path, sizeof path, "%s/log.txt", plat_data_dir());
    log_init(path);
    if (getenv("BENCH_LATER")) bench_later_us = (int64_t)atoll(getenv("BENCH_LATER")) * 1000000;
    const char *lv = getenv("TSTO_LOG");
    if (lv && !strcmp(lv, "debug")) log_set_level(LOG_DEBUG);
    plat_install_crash_handler();

    bionic_init();
    bionic_register_all();
    sym_register_table(g_gl_syms);
    sym_register_table(g_al_syms);
#ifdef REAL_GL
    bench_gl_register();
#else
    sym_register_table(g_gl_bench_syms);
#endif
    if (getenv("BENCH_SIZE")) sscanf(getenv("BENCH_SIZE"), "%dx%d", &bench_width, &bench_height);
    bench_real_width = bench_width;
    bench_real_height = bench_height;
    if (getenv("BENCH_PICTURE")) sscanf(getenv("BENCH_PICTURE"), "%dx%d", &bench_real_width, &bench_real_height);
    JavaConfig jc = { .width = bench_width, .height = bench_height, .language = "en", .country = "US" };
    java_configure(&jc);
    jni_init();
    server_start();

    const char *lib_dir = argv[1];
    if (!strcmp(argv[1], "setup")) {
        char msg[512] = "";
        SetupResult r = setup_run(NULL, NULL, msg, sizeof msg);
        printf("setup: %s\n", r == SETUP_OK ? "ok" : msg);
        if (r != SETUP_OK) return 1;
        lib_dir = setup_lib_dir();
    }
    // The content packages, as main_vita.c does it (BENCH_NO_PACKAGES=1: stopped at once, so the game unpacks them)
    PackagesResult pr;
    packages_prepare(getenv("BENCH_NO_PACKAGES") ? stop : NULL, NULL, &pr);
    printf("packages: %d of %d ready, %d unpacked, %d repaired, %d missing\n", pr.ready, pr.total, pr.unpacked, pr.repaired, pr.missing);
    snprintf(path, sizeof path, "%s/init-meta.txt", plat_data_dir());
    char *meta = read_text(path);
    if (!meta) LOGW("bench", "no %s: the game gets no settings", path);
    GameSetup gs = { .lib_dir = lib_dir, .width = bench_width, .height = bench_height, .init_meta = meta ? meta : "",
                     .game_log = getenv("TSTO_GAME_LOG") != NULL };
    gameicons_prepare();
#ifdef BENCH_MENU
    char signs[300];
    snprintf(signs, sizeof signs, "%s/app/menu-icons.bin", plat_data_dir());
    gameicons_for_menu(signs, pr.ready);
    player_icons(signs);
#endif
#ifdef BENCH_MENU
    const GameIcon money = gameicon_money();
    overlay_money(money.pixels, money.w, money.h);
#endif
    if (!game_load(&gs)) { printf("load failed\n"); return 1; }
    printf("libraries loaded\n");
    if (getenv("BENCH_CHECK_XML")) {
        int wrong = check_xml(getenv("BENCH_CHECK_XML"), scorpio_base());
        printf("bench run done\n");
        return wrong;
    }
    if (getenv("BENCH_CHECK_ORDER")) check_order(scorpio_base());
    else if (getenv("BENCH_CHECK_ROADS")) check_road_maps();
    // The window of the daily tasks opens by itself in a late town
    if (getenv("BENCH_NO_DAILY")) so_hook_arm(scorpio_base() + 0xf5bb50, (void *)no_window);
#ifdef WHERE
    where_start(getenv("BENCH_WHERE"));
#endif
#ifdef BENCH_MENU
    screen_open();                               // the same order as main_vita.c: these take and leave video memory
    if (getenv("BENCH_HOLE")) { menu_prepare(); screen_close(); }        // (as 0.2.8 did it)
    else { screen_close(); menu_prepare(); }
#endif
#ifdef REAL_GL
    bench_gl_start();
    ready_make_room();
#endif
    if (!game_start()) { printf("start failed\n"); return 1; }
    printf("game started\n");
#ifdef BENCH_MENU
    watch_start(bench_real_width, bench_real_height);
    menu_towns();
    bench_gl_pictures();
#endif
    stack_report("for the start");
    // BENCH_TAPS="frame:x:y,...": a tap (finger down, up 4 frames later) at these frames, on the 960x544 screen
    static struct { int f, x, y; } taps[1024];
    int ntaps = 0;
    if (getenv("BENCH_TAPS")) {
        static char list[16384];
        snprintf(list, sizeof list, "%s", getenv("BENCH_TAPS"));
        for (char *t = strtok(list, ","); t && ntaps < 1024; t = strtok(NULL, ","))
            if (sscanf(t, "%d:%d:%d", &taps[ntaps].f, &taps[ntaps].x, &taps[ntaps].y) == 3) ntaps++;
    }
    char town[48] = "";
    unsigned choose_after = 0;
    uint64_t started = plat_ms();
    if (getenv("BENCH_TOWN") && sscanf(getenv("BENCH_TOWN"), "%47[^:]:%u", town, &choose_after) >= 1) towns_ask();
    int seconds = getenv("BENCH_PLAY") ? atoi(getenv("BENCH_PLAY")) : 0;
    for (int f = 1; f <= frames; f++) {
        uint64_t t0 = plat_ms();
#ifdef BENCH_MENU                                // as in main_vita.c
        watch_frame();
        if (!menu_settle()) { printf("the app would start again now\n"); break; }
        if (menu_leads() && game_stage() != GAME_IN_TOWN && !game_goes_on()) { plat_sleep_ms(16); f--; continue; }
        if (getenv("BENCH_PAUSE") && game_stage() == GAME_IN_TOWN && !menu_leads() && f % 400 == 0) { LOGI("bench", "the START menu says %d", (int)menu_pause(false)); game_settings("after the menu"); }
        if (menu_asks()) { watch_pause(true); LOGI("bench", "the question about the missions: %d", (int)menu_pause(true)); watch_pause(false); game_settings("after the menu"); }
        if (!menu_leads())
#endif
        {
            if (getenv("BENCH_CONTROL") && game_stage() == GAME_IN_TOWN) {
                play_lift();
                if (!control(getenv("BENCH_CONTROL"))) break;
#ifdef BENCH_MENU
                const PadView view = pad_view();
                overlay_show(&view, game_width(), game_height(), true);
#endif
            } else if (seconds && !play(seconds)) break;
        }
        for (int i = 0; i < ntaps; i++) {
            if (f == taps[i].f) { LOGI("bench", "tap at %d,%d (frame %d)", taps[i].x, taps[i].y, f); game_touch(0, 0, taps[i].x, taps[i].y); }
            if (f == taps[i].f + 4) game_touch(2, 0, taps[i].x, taps[i].y);
        }
        if (town[0]) {
            if (!towns_decided() && plat_ms() - started > choose_after * 1000u) { LOGI("bench", "choosing %s", town); towns_choose(town); }
            if (game_stage() != GAME_IN_TOWN && !game_goes_on()) { plat_sleep_ms(16); f--; continue; }
        }
        uint64_t begun = plat_us();
        if (f == 1) work_main_thread();
        game_watch_memory();
#ifdef REAL_GL
        // As in main_vita.c: "Smooth map" (settings: smooth-map=1; in the middle of a run: "smooth 0|1")
        const bool smooth = game_stage() == GAME_IN_TOWN && settings_number("smooth-map", 0) != 0 && show_can();
        if (smooth != show_is_on()) { if (smooth) pace_split(show_starts(false)); else { show_stops(); pace_split(false); } }
        show_begin_frame();
#endif
        game_frame();
#ifdef REAL_GL
        if (!show_end_frame()) { bench_gl_frame(); show_was_shown(); }
#endif
        work_frame((uint32_t)(plat_us() - begun));
        if (getenv("COST_OUT") && (control_part() || (plat_us() - begun > 800000 && !getenv("COST_ASKED")))) {     // a mark for bench/cost; COST_ASKED: only by "part"
            static unsigned marks;
            LOGI("bench", "part %u of the costs ends here (a frame of %u ms; %d frames in all)", ++marks, (unsigned)((plat_us() - begun) / 1000), f);
            syscall(SYS_getpriority, 0x5453, marks);
        }
        if (f % 60 == 0 || f == 1 || f == frames) report(f, plat_ms() - t0);
        if (f == 60) stack_report("up to frame 60");
#ifdef REAL_GL
        if (f == 300) shaders_work();
#endif
        if (f % 600 == 0) stack_report("so far");
    }
    stack_report("in all");
    printf("kernel objects: %d at most, of the Vita's %d\n", bench_objects_most(), OBJECTS_LIMIT);
    // BENCH_RF=1: ScorpioDLCIndex::receiveFile (libscorpio+0x476d08) for a file no package waits for;
    // without the guard in patches.c this is the 0.1.3 crash (fault address 0x10)
    if (getenv("BENCH_RF")) {
        const uintptr_t base = scorpio_base();
        void *index = *(void **)(base + 0x1a45168);
        printf("receiveFile test: index object %p\n", index);
        if (index) {
            ((void (*)(void *, const char *, void *, void *, int))(base + 0x476d08))(index, "bench-unknown-r1.zip", NULL, NULL, 0);
            printf("receiveFile test: returned\n");
        }
    }
#ifdef REAL_GL
    gl_let_go();
#endif
    rf_give_way();
    const bool saved = game_save_and_pause();        // (as save_and_close() in main_vita.c)
    LOGI("bench", saved ? "closing: town saved" : "closing: no town save came");
    log_close();
    printf("bench run done\n");
    return 0;
}
