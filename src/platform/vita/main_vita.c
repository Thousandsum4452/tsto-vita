// The Vita app: checks what it needs, sets the game up from the user's APK on first start, unpacks the game's
// content, then runs the game.
//
//   ux0:data/tsto-vita/game.apk      the user's APK (they copy it there)
//   ux0:data/tsto-vita/dlc/          the game's content (the user's own files, they copy them there)
//   ux0:data/tsto-vita/log.txt       this run's log (the run before is only kept when it went wrong: log.c)
//   ux0:data/tsto-vita/lib, app/     what setup took from the APK, the unpacked content; prefs.txt, init-meta.txt
//
// Which town: chosen on a menu over the game's title picture, while the game goes on loading (menu.c).
// Controls: touch is the game's touch; the buttons and sticks are game/pad.c. START opens the menu (menu.c). START + SELECT held for one
// second: save and close.
#include "menu.h"
#include "screen.h"
#include "watch.h"
#include "../memory.h"
#include "../platform.h"
#include "../../android/readfile.h"
#include "../../android/bionic.h"
#include "../../android/savefiles.h"
#include "../../content/packages.h"
#include "../../content/ready.h"
#include "../../game/still.h"
#include "../../core/log.h"
#include "../../core/settings.h"
#include "../../core/tidy.h"
#include "../../core/work.h"
#include "../../game/game.h"
#include "../../game/gameicons.h"
#include "../../game/pace.h"
#include "../../game/pad.h"
#include "../../game/saves.h"
#include "../../game/touch.h"
#include "../../gfx/batch.h"
#include "../../gfx/gl_vita.h"
#include "../../gfx/show.h"
#include "../../gfx/shaders.h"
#include "../../jni/java_side.h"
#include "../../setup/livearea.h"
#include "../../setup/setup.h"
#include "../../server/server.h"
#include "../../server/town.h"
#include "../../ui/overlay.h"
#include "../../ui/pause.h"
#define AL_ALEXT_PROTOTYPES
#include <AL/alc.h>
#include <AL/alext.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <psp2/appmgr.h>
#include <psp2/apputil.h>
#include <psp2/ctrl.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <vitaGL.h>

#define APP_VERSION "0.5.6 test 1"

int _newlib_heap_size_user = HEAP_MB << 20;     // (how the memory is shared out: memory.h)
// The game starts and draws on this thread (30 KB of stack are enough for it on the bench), and the Vita's shader compiler
// runs on it. An app gets 256 KB unless it asks for more here; the Makefile keeps this setting in the link, log_stack()
// says in the log what came of it.
unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;

extern const SymEntry g_gl_syms[], g_al_syms[], g_gl_vita_syms[];
extern bool plat_vita_kubridge_ok(void);

// When an app crashes the Vita writes a report into ux0:data. A log that just stops doesn't tell a crash from an app closed with the PS button; whether there is
// a report from that moment does
static void log_crash_reports(void) {
    char path[300], newest[128] = "";
    struct stat st;
    snprintf(path, sizeof path, "%s/log-2.txt", plat_data_dir());
    const time_t last_line = stat(path, &st) == 0 ? st.st_mtime : 0;
    time_t when = 0;
    int n = 0;
    DIR *d = opendir("ux0:data");
    for (struct dirent *e; d && (e = readdir(d)) != NULL; ) {
        if (strncmp(e->d_name, "psp2core-", 9)) continue;
        n++;
        snprintf(path, sizeof path, "ux0:data/%s", e->d_name);
        if (stat(path, &st) == 0 && st.st_mtime >= when) { when = st.st_mtime; snprintf(newest, sizeof newest, "%s", e->d_name); }
    }
    if (d) closedir(d);
    if (!n) { LOGI("vita", "no crash reports in ux0:data"); return; }
    LOGI("vita", "crash reports in ux0:data: %d, the newest: %s", n, newest);
    if (last_line && when + 5 >= last_line && when <= last_line + 180) LOGW("vita", "THE START BEFORE THIS ONE CRASHED: send ux0:data/%s with log-2.txt", newest);
}

static void log_memory(const char *when) {
    SceKernelFreeMemorySizeInfo info = { .size = sizeof info };
    sceKernelGetFreeMemorySize(&info);
    LOGI("vita", "free memory %s: main %u MB, video %u MB, phycont %u MB", when,
         (unsigned)(info.size_user >> 20), (unsigned)(info.size_cdram >> 20), (unsigned)(info.size_phycont >> 20));
}

// The Vita lets an app have 2048 kernel objects in all, and refuses the next (src/android/libc_pthread.c). How many more
// does it give? Makes semaphores until it refuses, or until there are `most`, and deletes them again. (During the game
// only for a few: its threads may need some at that moment.)
static int objects_free(int most, int *refused) {
    static SceUID made[2048];
    int n = 0;
    SceUID id = 0;
    while (n < most && (id = sceKernelCreateSema("room", 0, 0, 1, NULL)) >= 0) made[n++] = id;
    for (int i = 0; i < n; i++) sceKernelDeleteSema(made[i]);
    *refused = id < 0 ? id : 0;
    return n;
}
static void log_objects(const char *when) {
    int refused, n = objects_free(2048, &refused);
    if (refused) LOGI("vita", "room for %d more kernel objects %s, then the Vita refuses (%#x)", n, when, (unsigned)refused);
    else LOGI("vita", "room for %d more kernel objects %s, or more", n, when);
}

// The main thread's stack: how big it is, and how much of it was never used. At start the unused part is filled with a
// pattern; what is left of the pattern was never touched since. Little left: something needs even more.
#define STACK_PATTERN 0x57ac57acu
static void log_stack(const char *when) {
    static uint32_t *lowest;
    SceKernelThreadInfo info = { .size = sizeof info };
    if (sceKernelGetThreadInfo(sceKernelGetThreadId(), &info) < 0) return;
    if (!lowest) {
        lowest = info.stack;
        for (uint32_t *p = lowest, *end = (uint32_t *)__builtin_frame_address(0) - 1024; p < end; p++) *p = STACK_PATTERN;
        LOGI("vita", "the main thread has a stack of %u KB", (unsigned)(info.stackSize >> 10));
        if ((unsigned)info.stackSize < sceUserMainThreadStackSize) LOGE("vita", "that is less than the %u KB it should be", sceUserMainThreadStackSize >> 10);
        return;
    }
    const uint32_t *p = lowest;
    while (*p == STACK_PATTERN) p++;
    LOGI("vita", "the main thread's stack %s: %u KB used at most, %u KB never", when,
         (unsigned)((info.stackSize - (size_t)((const char *)p - (const char *)lowest)) >> 10), (unsigned)((p - lowest) >> 8));
}

// Shows a problem on the text screen and ends the app once Cross is pressed.
static void stop_with(const char *title, const char *msg, const char *hint) {
    LOGE("vita", "%s: %s", title, msg);
    screen_open();
    screen_clear(title);
    screen_error("%s", msg);
    if (hint) { screen_line(" "); screen_line("%s", hint); }
    screen_line(" ");
    screen_line("The log is ux0:data/tsto-vita/log.txt");
    screen_wait_button("Press X to close.");
    plat_exit(1);
}

static bool file_exists(const char *path) { struct stat st; return stat(path, &st) == 0; }

// START + SELECT held for one second. Call it often, with the time they were first seen kept in *since.
static bool combo_closes(uint64_t *since) {
    if (!watch_combo_held()) *since = 0;
    else if (!*since) *since = plat_ms();
    return *since && plat_ms() - *since > 1000;
}

static void setup_progress(const char *what, float f, void *u) {
    (void)u;
    char label[160];
    snprintf(label, sizeof label, "%s... %d%%", what, (int)(f * 100));
    screen_progress(f, label);
}

// ---- the game's content -------------------------------------------------------------------------------
typedef struct { const char *what; uint64_t started, drawn, awake, combo; } ContentBar;

// Draws the bar ten times a second at most, with the time that is left; false when the user wants to stop
static bool content_progress(const char *what, float f, void *u) {
    ContentBar *b = u;
    uint64_t now = plat_ms();
    if (b->what != what) { b->what = what; b->started = now; b->drawn = 0; }
    if (now - b->drawn < 100) return true;
    b->drawn = now;
    if (now - b->awake > 5000) { b->awake = now; sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); }   // no sleep
    char label[160], left[48] = "";
    uint64_t spent = now - b->started;
    if (f > 0.02f && spent > 10000) {
        unsigned s = (unsigned)((double)spent / 1000 * (1 - f) / f);
        if (s >= 90) snprintf(left, sizeof left, ", about %u minutes left", (s + 30) / 60);
        else snprintf(left, sizeof left, ", about %u seconds left", s);
    }
    snprintf(label, sizeof label, "%s... %d%%%s", what, (int)(f * 100), left);
    screen_progress(f, label);
    return !combo_closes(&b->combo);
}

static void close_normally(void) {
    log_close();
    sceKernelExitProcess(0);
}

// Makes sure the content is unpacked and whole (packages.h). It ends the app when the user stops it; when
// something is missing it says so, and the user may start the game anyway.
static int prepare_content(void) {               // how many packages there are
    screen_clear("TSTO Vita - the game's content");
    screen_line("Checking that the game's content is complete. After this first time that takes a few seconds.");
    screen_line(" ");
    screen_line("Content that is not unpacked yet is unpacked now, which takes much longer. You can stop by holding "
                "START + SELECT: the next start goes on from there.");
    ContentBar bar = {0};
    PackagesResult r;
    packages_prepare(content_progress, &bar, &r);
    if (r.stopped) { LOGI("vita", "stopped by the user while preparing the content"); close_normally(); }
    if (r.total && r.ready == r.total) return r.ready;

    screen_clear("TSTO Vita - the game's content is not complete");
    if (!r.total) {
        screen_error("There is no content list (dlc/DLCIndex.zip) on the memory card.");
        screen_line(" ");
        screen_line("Copy your own content files into ux0:data/tsto-vita/dlc: DLCIndex.zip, the 4.69 index "
                    "and the package folders. Then start this app again.");
    } else if (r.need_mb) {
        screen_error("Not enough free space: %u MB is needed, %u MB is free.", r.need_mb, r.free_mb);
        screen_line(" ");
        screen_line("The game needs its content unpacked. Make room on the memory card, then start this app again.");
    } else if (r.missing) {
        screen_error("%d of the game's %d content files are missing or damaged.", r.missing, r.total);
        screen_line(" ");
        screen_line("Their names are in ux0:data/tsto-vita/missing-content.txt. Copy those files into the dlc "
                    "folder next to it, then start this app again.");
    } else {
        screen_error("Writing to the memory card failed. Is it full, or damaged?");
    }
    screen_line(" ");
    screen_line("Like this the game will most likely stop with an error.");
    screen_wait_button("Press X to start it anyway, or close this app with the PS button.");
    return r.ready;
}

// ---- touch: the Vita's front panel (1920x1088) -> the game's screen (touch.c) -------------------------------------------
static void poll_touch(void) {
    const ScreenSize game = { game_width(), game_height() };
    enum { MOMENTS = 64 };                       // what the Vita keeps: about a second
    static SceTouchData seen[MOMENTS];
    int n = sceTouchPeek(SCE_TOUCH_PORT_FRONT, seen, MOMENTS);
    if (n < 1) n = sceTouchPeek(SCE_TOUCH_PORT_FRONT, seen, 1);              // (at least what is there now)
    static SceTouchData last;
    // (what is ours never was a touch for the game, also when it looks back at the last moments)
    const bool ours = sceTouchPeek(SCE_TOUCH_PORT_FRONT, &last, 1) > 0 && last.reportNum <= 1 &&
                      pad_touch(last.reportNum, last.report[0].x * game.width / 1920, last.report[0].y * game.height / 1088);
    for (int done = 0; done < n; done++) {       // the oldest first, whatever order they come in; old ones are left out there
        int first = 0;
        for (int i = 1; i < n; i++) if (seen[i].timeStamp < seen[first].timeStamp) first = i;
        TouchPoint p[10];
        int k = 0;
        for (unsigned i = 0; !ours && i < seen[first].reportNum && i < SCE_TOUCH_MAX_REPORT && k < 10; i++)
            p[k++] = (TouchPoint){ seen[first].report[i].id, seen[first].report[i].x * game.width / 1920, seen[first].report[i].y * game.height / 1088 };
        touch_sample(seen[first].timeStamp, p, k);
        seen[first].timeStamp = UINT64_MAX;
    }
    if (!ours && sceTouchPeek(SCE_TOUCH_PORT_FRONT, seen, 1) > 0 && seen[0].reportNum) pad_rest();       // (then no pointer is needed)
}

// ---- the buttons and sticks -> what the game gets of them (pad.c) ------------------------------------------------------------
// What was pressed since the last frame counts, also when it is up again by now
static PadState read_pad(void) {
    static const struct { unsigned vita; PadButton ours; } buttons[] = {
        { SCE_CTRL_UP, PAD_UP }, { SCE_CTRL_RIGHT, PAD_RIGHT }, { SCE_CTRL_DOWN, PAD_DOWN }, { SCE_CTRL_LEFT, PAD_LEFT }, { SCE_CTRL_CROSS, PAD_CROSS },
        { SCE_CTRL_CIRCLE, PAD_CIRCLE }, { SCE_CTRL_SQUARE, PAD_SQUARE }, { SCE_CTRL_TRIANGLE, PAD_TRIANGLE }, { SCE_CTRL_LTRIGGER, PAD_L }, { SCE_CTRL_RTRIGGER, PAD_R },
        { SCE_CTRL_SELECT, PAD_SELECT }, { SCE_CTRL_START, PAD_START } };
    enum { MOMENTS = 16 };
    static SceCtrlData seen[MOMENTS];
    static uint64_t last;
    int n = sceCtrlPeekBufferPositive(0, seen, MOMENTS), newest = 0;
    if (n < 1) n = sceCtrlPeekBufferPositive(0, seen, 1);
    if (n < 1) return (PadState){ 0 };
    unsigned down = 0;
    for (int i = 0; i < n; i++) {
        if (seen[i].timeStamp > seen[newest].timeStamp) newest = i;
        if (seen[i].timeStamp > last) down |= seen[i].buttons;
    }
    const SceCtrlData *now = &seen[newest];
    if (now->timeStamp <= last) down = now->buttons;
    last = now->timeStamp;
    PadState p = { 0, (float)(now->lx - 128) / 127, (float)(now->ly - 128) / 127, (float)(now->rx - 128) / 127, (float)(now->ry - 128) / 127 };
    for (size_t i = 0; i < sizeof buttons / sizeof *buttons; i++) if (down & buttons[i].vita) p.held |= 1u << buttons[i].ours;
    return p;
}

// ---- the console's speed ---------------------------------------------------------------------------------------------------------
// The highest an app gets. After standby the Vita may have gone back to its usual ones, so they are looked at every two seconds.
enum { ARM_MHZ = 444, BUS_MHZ = 222, GPU_MHZ = 222, XBAR_MHZ = 166 };
static void set_clocks(void) {
    scePowerSetArmClockFrequency(ARM_MHZ);
    scePowerSetBusClockFrequency(BUS_MHZ);
    scePowerSetGpuClockFrequency(GPU_MHZ);
    scePowerSetGpuXbarClockFrequency(XBAR_MHZ);
}
static int g_battery = -1;                       // percent, two seconds ago at most
static void keep_clocks(bool look) {
    static uint64_t next;
    if (!look && plat_ms() < next) return;
    next = plat_ms() + 2000;
    g_battery = scePowerGetBatteryLifePercent();
    const int arm = scePowerGetArmClockFrequency(), bus = scePowerGetBusClockFrequency(), gpu = scePowerGetGpuClockFrequency();
    if (arm >= ARM_MHZ - 1 && bus >= BUS_MHZ - 1 && gpu >= GPU_MHZ - 1) return;
    set_clocks();
    LOGI("vita", "the console ran at %d MHz (bus %d, graphics %d): set to %d again", arm, bus, gpu, scePowerGetArmClockFrequency());
}

// ---- running ---------------------------------------------------------------------------------------------
static bool start_pressed(void) {                // pressed and let go again, without SELECT
    static bool down, spoiled;
    SceCtrlData pad;
    sceCtrlPeekBufferPositive(0, &pad, 1);
    if (pad.buttons & SCE_CTRL_START) { if (!down) spoiled = false; down = true; spoiled |= (pad.buttons & SCE_CTRL_SELECT) != 0; return false; }
    bool was = down && !spoiled;
    down = false;
    return was;
}

static void sound_waits(bool wait) {
    ALCcontext *c = alcGetCurrentContext();
    ALCdevice *d = c ? alcGetContextsDevice(c) : NULL;
    if (d) { if (wait) alcDevicePauseSOFT(d); else alcDeviceResumeSOFT(d); }
}

static MenuAnswer open_menu(bool asks) {
    pad_rest();
    touch_lift_all();
    glFinish();
    watch_pause(true);
    sound_waits(true);
    MenuAnswer a = menu_pause(asks);
    sound_waits(false);
    watch_pause(false);
    game_settings("after the menu");
    saves_soon();
    return a;
}

static MenuAnswer run(void) {
    uint64_t combo = 0;
    while (!combo_closes(&combo)) {
        if (!menu_settle()) return MENU_RESTART;
        if (java_wants_to_leave()) break;
        static bool in_town;
        if (!in_town && game_stage() == GAME_IN_TOWN) { in_town = true; game_settings("a town is open"); }
        if (menu_leads() && game_stage() != GAME_IN_TOWN && !game_goes_on()) {        // the game waits for the user's choice
            watch_frame();
            plat_sleep_ms(16);
            continue;
        }
        // One frame more before the menu opens: without the pointer and the tips, since that picture stays behind it
        static bool wanted, asks;
        if (wanted) { const bool only = asks; wanted = asks = false; MenuAnswer a = open_menu(only); if (a != MENU_GO_ON) return a; }
        if (start_pressed() && !menu_is_open()) { wanted = true; pad_rest(); }
        else if (!wanted && menu_asks()) { wanted = asks = true; pad_rest(); }
        watch_frame();
        uint64_t begun = plat_us();
        const int slept = bionic_notice_sleep();
        // (for "the battery drains with the screen off": did the Vita really sleep, and what did it cost?)
        if (slept) LOGI("vita", "after %d s of standby the battery is at %d%% (%d%% before it)", slept, scePowerGetBatteryLifePercent(), g_battery);
        keep_clocks(slept != 0);
        if (slept) watch_closely();
        if (!menu_is_open() && !wanted) {
            poll_touch();
            const PadState pad = read_pad();
            pad_frame(&pad);
            touch_deliver();
        }
        static const PadView put_away = { .tips = { { PAD_TRIANGLE, "Show the player" } }, .tip_count = 1 };
        const PadView view = menu_is_open() ? put_away : pad_view();
        overlay_show(&view, game_width(), game_height(), menu_is_open() || settings_number("tips", 1) != 0);
        game_watch_memory();
        livearea_frame();
        // START > Video > "Smooth map": the map is shown by a thread of its own. (Not in the last frame before our menu opens: that one stays behind it)
        const bool smooth = !wanted && !menu_is_open() && game_stage() == GAME_IN_TOWN && settings_number("smooth-map", 0) != 0 && show_can();
        if (smooth != show_is_on()) {
            if (smooth) pace_split(show_starts(settings_number("steady-30", 0) != 0)); else { show_stops(); pace_split(false); }
        }
        show_begin_frame();
        game_frame();
        if (show_end_frame()) watch_drawn();
        else {
            batch_end_frame();
            watch_drawn();
            const unsigned screens = pace_screens();
            eglSwapInterval(0, (EGLint)screens);
            const uint64_t done = work_begin();
            vglSwapBuffers(GL_FALSE);
            work_end(WORK_SHOWING, done, 0);
            show_was_shown();
        }
        work_frame((uint32_t)(plat_us() - begun));
        static int drawn;
        if (++drawn == 300) shaders_work();
    }
    return MENU_CLOSE;
}

// The game saves when it is paused (its own threads do the work). With a town in play that makes it send the town
// to the built-in server: that save is waited for (15 seconds at most), then a moment for the game to finish.
static void save_and_close(bool restart) {
    LOGI("vita", restart ? "saving, then starting again" : "closing");
    show_stops();
    pace_split(false);
    watch_closing(town_in_play() ? "Saving your town..." : restart ? "Starting again..." : "Closing...");
    gl_let_go();
    rf_give_way();                               // (the save of a big town needs memory four times its size)
    const bool saved = game_save_and_pause();
    if (town_in_play()) LOGI("vita", saved ? "town saved" : "no town save came in 15 seconds");
    plat_sleep_ms(1000);
    if (!sf_flush(10000)) LOGW("vita", "the game's own files are not all on the card yet");
    log_stack("in the whole run");
    if (restart) {
        log_close();
        int e = sceAppMgrLoadExec("app0:eboot.bin", NULL, NULL);             // does not come back when it works
        (void)e;
    }
    close_normally();
}

int main(void) {
    SceAppUtilInitParam ip;
    SceAppUtilBootParam bp;
    memset(&ip, 0, sizeof ip);
    memset(&bp, 0, sizeof bp);
    sceAppUtilInit(&ip, &bp);
    set_clocks();
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);

    tidy_data_folder(plat_data_dir());                   // what-is-what.txt; old files gone
    char path[256];
    snprintf(path, sizeof path, "%s/log.txt", plat_data_dir());
    log_init(path);
    LOGI("vita", "TSTO Vita %s, built %s", APP_VERSION, __DATE__);
    LOGI("vita", "main is at %p (in the .elf: arm-vita-eabi-nm)", (void *)(uintptr_t)main);      // for the addresses in a crash report
    if (file_exists("ux0:data/tsto-vita/debug-log")) log_set_level(LOG_DEBUG);   // more detail when asked
    log_crash_reports();
    log_memory("at start");
    log_stack("");
    log_objects("at start");

    // What the app needs on the console
    if (!plat_vita_kubridge_ok())
        stop_with("kubridge is missing",
                  "This app needs the kubridge plugin (kubridge.skprx, version 0.3 or newer).",
                  "Add it under *KERNEL in ur0:tai/config.txt (or ux0:tai/config.txt) and reboot.");
    plat_install_crash_handler();
    if (!file_exists("ur0:data/libshacccg.suprx") && !file_exists("ur0:data/external/libshacccg.suprx"))
        stop_with("Shader compiler missing",
                  "The game's graphics need libshacccg.suprx in ur0:data/.",
                  "Extract it with ShaRKBR33D (search for it on the Vita homebrew sites), then start again.");

    // First start (or a new APK): take the game's files out of the user's APK
    screen_open();
    screen_clear("TSTO Vita - getting ready");
    screen_line("Checking the game files...");
    char msg[512] = "";
    SetupResult r = setup_run(setup_progress, NULL, msg, sizeof msg);
    if (r == SETUP_NO_APK) stop_with("Game files needed", msg, "Use the APK of your own copy of the game. Nothing of the game comes with this app.");
    if (r != SETUP_OK) stop_with("Setup failed", msg, NULL);
    const int packages = prepare_content();
    char signs[300];
    snprintf(signs, sizeof signs, "%s/app/menu-icons.bin", plat_data_dir());
    gameicons_for_menu(signs, packages);
    player_icons(signs);
    livearea_prepare();
    if (pad_cross_wanted()) {
        gameicons_prepare();
        const GameIcon money = gameicon_money();
        overlay_money(money.pixels, money.w, money.h);
    }
    pause_owner();
    const ScreenSize game = { UI_W, UI_H }, picture = pause_picture_size();

    // Load the game's libraries before vitaGL takes its share of the memory
    screen_clear("TSTO Vita - starting the game");
    screen_line("Loading the game...");
    bionic_init();
    bionic_register_all();
    sym_register_table(g_gl_syms);
    sym_register_table(g_al_syms);
    sym_override_table(g_gl_vita_syms);
    sym_override_table(g_shader_syms);
    batch_install();
    JavaConfig jc = { .width = game.width, .height = game.height, .language = "en", .country = "US" };
    java_configure(&jc);
    jni_init();
    server_start();
    char *meta = setup_load_init_meta();
    // game_log: the game's own log lines (its states, menus and errors) go to log.txt under [game]
    GameSetup gs = { .lib_dir = setup_lib_dir(), .width = game.width, .height = game.height, .init_meta = meta ? meta : "",
                     .game_log = true };
    if (!game_load(&gs)) stop_with("The game did not load", "Loading the game's libraries failed.", "Please send the log.");
    log_memory("after loading the game");
    // The text screen goes before the menus get their pictures: video memory is one piece, and what the text screen leaves
    // behind must not end up as a hole in front of them. (0.2.8 did it the other way round: vitaGL got no video memory.)
    screen_close();
    menu_prepare();

    LOGI("vita", "the game thinks of a screen of %dx%d, its picture is %dx%d", game.width, game.height, picture.width, picture.height);
    gl_keep_fast();
    vglSetCircularPoolSize(VERTICES_MB << 20);
    vglInitExtended(0, picture.width, picture.height, KEEP_FREE_MB << 20, SCE_GXM_MULTISAMPLE_NONE);
    gl_screen(game.width, game.height, picture.width, picture.height);
    gl_squeeze(settings_number("squeezed-pictures", 0) != 0);
    ready_make_room();
    log_memory("after starting the graphics");
    shaders_prepare();
    log_stack("after making the shaders");
    log_objects("before the game starts");
    watch_start(picture.width, picture.height);
    work_main_thread();
    plat_thread_is(THREAD_DRAWS);
    if (!game_start()) { LOGE("vita", "the game did not start"); log_flush(); plat_exit(1); }
    menu_towns();
    MenuAnswer end = run();
    save_and_close(end == MENU_RESTART);
    return 0;
}
