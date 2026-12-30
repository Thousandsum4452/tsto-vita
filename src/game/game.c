// Loading the game and calling it in Android's order.
//
// Loading: each library's constructors, then its JNI_OnLoad, libNimble before the game (the game's
// constructors need the JavaVM libNimble's JNI_OnLoad keeps; Untapped's notes, docs/BOOTING.md).
// Starting: see game_start().
#include "options.h"
#include "language.h"
#include "game.h"
#include "../gfx/gl_vita.h"
#include "gameicons.h"
#include "loadpic.h"
#include "ahead.h"
#include "around.h"
#include "buildings.h"
#include "checks.h"
#include "donuts.h"
#include "events.h"
#include "faraway.h"
#include "farsigns.h"
#include "history.h"
#include "missions.h"
#include "names.h"
#include "order.h"
#include "../android/spare.h"
#include "hud.h"
#include "idle.h"
#include "shapes.h"
#include "shop.h"
#include "signs.h"
#include "size.h"
#include "unseen.h"
#include "pace.h"
#include "laying.h"
#include "pad.h"
#include "packed.h"
#include "pages.h"
#include "pictures.h"
#include "sounds.h"
#include "patches.h"
#include "roads.h"
#include "roadtool.h"
#include "saves.h"
#include "scripts.h"
#include "signatures.h"
#include "speed.h"
#include "spots.h"
#include "squares.h"
#include "steps.h"
#include "still.h"
#include "texts.h"
#include "tiles.h"
#include "crowd.h"
#include "edges.h"
#include "unpack.h"
#include "values.h"
#include "view.h"
#include "visits.h"
#include "../android/bionic.h"
#include "touch.h"
#include "../android/readfile.h"
#include "../content/album.h"
#include "../core/log.h"
#include "../core/pause.h"
#include "../core/settings.h"
#include "../jni/java_side.h"
#include "../loader/so_loader.h"
#include "../platform/platform.h"
#include "../content/in_order.h"
#include "../server/town.h"
#include "../server/towns.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define BRIDGE "com/bight/android/jni/BGCoreJNIBridge"
#define SCORPIO "com/ea/simpsons/ScorpioJNI"

static GameSetup g_setup;
static const char *const g_libs[] = { "libc++_shared.so", "libNimble.so", "libscorpio-neon.so" };

static void *read_file(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    void *buf = len > 0 ? malloc((size_t)len) : NULL;
    if (buf && fread(buf, 1, (size_t)len, f) != (size_t)len) { free(buf); buf = NULL; }
    fclose(f);
    if (buf) *n = (size_t)len;
    return buf;
}

typedef int (*JniOnLoadFn)(JavaVM *vm, void *reserved);

bool game_load(const GameSetup *s) {
    g_setup = *s;
    SoModule *mods[3];
    for (int i = 0; i < 3; i++) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s", s->lib_dir, g_libs[i]);
        size_t n = 0;
        void *data = read_file(path, &n);
        if (!data) { LOGE("game", "cannot read %s", path); return false; }
        mods[i] = so_load(g_libs[i], data, n);
        free(data);                               // so_load copied what it needs
        if (!mods[i]) { LOGE("game", "cannot load %s", g_libs[i]); return false; }
    }
    for (int i = 0; i < 3; i++)
        if (!so_link(mods[i])) { LOGE("game", "cannot link %s", g_libs[i]); return false; }
    texts_apply(mods[2]);                         // texts and scripts: faster ways to look things up
    names_apply(mods[2]);
    speed_apply(mods[2]);
    scripts_apply(mods[2]);
    values_apply(mods[2]);
    signatures_apply(mods[2]);
    unpack_apply(mods[2]);
    roads_apply(mods[2]);
    roadtool_apply(mods[2]);
    checks_apply(mods[2]);
    history_apply(mods[2]);
    order_apply(mods[2]);
    buildings_apply(mods[2]);
    shop_apply(mods[2]);
    visits_apply(mods[2]);
    squares_apply(mods[2]);
    view_apply(mods[2], s->width, s->height);
    faraway_apply(mods[2]);
    shapes_apply(mods[2]);
    unseen_apply(mods[2]);
    steps_apply(mods[2]);
    pages_apply(mods[2]);
    ahead_apply(mods[2]);
    idle_apply(mods[2]);
    packed_apply(mods[2]);
    pictures_apply(mods[2]);
    around_apply();
    sounds_apply(mods[2]);
    pace_apply(mods[2]);
    still_apply(mods[2]);
    saves_apply(mods[2]);
    spots_apply(mods[2]);
    options_apply(mods[2]);
    signs_apply(mods[2]);
    farsigns_apply(mods[2]);
    tiles_apply(mods[2]);
    crowd_apply(mods[2]);
    edges_apply(mods[2]);
    size_apply(mods[2]);
    game_settings(NULL);
    hud_apply(mods[2], s->width, s->height);
    laying_apply(mods[2]);
    pad_apply(mods[2], s->width, s->height);
    donuts_apply(mods[2]);
    missions_apply(mods[2]);
    events_apply(mods[2]);
    gameicons_prepare();
    loadpic_prepare();
    gl_sharpen(gameicons_sheet());
    patches_apply(mods[2]);                       // fixes inside libscorpio (patches.c)
    if (s->game_log) patches_game_log(mods[2]);   // the game's own log lines (AppCenterJava.Log)
    for (int i = 0; i < 3; i++) {
        uint64_t t0 = plat_ms();
        so_run_constructors(mods[i]);
        JniOnLoadFn onload = (JniOnLoadFn)so_symbol(mods[i], "JNI_OnLoad");
        if (onload) {
            int v = onload(jni_vm(), NULL);
            LOGI("game", "%s: JNI_OnLoad -> %#x", g_libs[i], v);
        }
        LOGI("game", "%s ready (%llu ms)", g_libs[i], (unsigned long long)(plat_ms() - t0));
    }
    // The Nimble components the game registered while loading: Java sets them up and restores them at once.
    java_nimble_lifecycle("setup");
    java_nimble_lifecycle("restore");
    return true;
}

// What Java's BGAndroidInfo holds (its constructor read in the game's Java code; values for the Vita).
static jobject make_android_info(void) {
    const char *assets = BIONIC_FILES_DIR;       // where the game reads its content and writes beside it
    jobject info = jni_new_object("com/bight/android/app/BGAndroidInfo");
    jni_set_field_int(info, "sdk_int", 21);
    jni_set_field_str(info, "deviceVersion", "5.0");
    jni_set_field_int(info, "screenOverride", 0);
    jni_set_field_bool(info, "mbExternalStorageUnusable", false);
    jni_set_field_int(info, "model", 0);         // device_unknown
    jni_set_field_str(info, "appVersion", "4.69.5");
    jni_set_field_str(info, "clientVersion", "4.69.5");
    jni_set_field_str(info, "deviceName", "PS Vita");
    jni_set_field_str(info, "manufacturerName", "Sony");
    jni_set_field_str(info, "appBundle", "base.apk");
    jni_set_field_str(info, "appPath", assets);
    jni_set_field_str(info, "writablePath", assets);
    jni_set_field_float(info, "screenScale", 1.0f);
    jni_set_field_int(info, "width", g_setup.width);
    jni_set_field_int(info, "height", g_setup.height);
    jni_set_field_float(info, "density", 1.5f);
    jni_set_field_float(info, "densityDPI", 240.0f);
    jni_set_field_int(info, "scaledDensity", 1);
    jni_set_field_int(info, "xdpi", 220);
    jni_set_field_int(info, "ydpi", 220);
    jni_set_field_int(info, "orientation", 2);   // landscape
    jni_set_field_int(info, "dpiFromCategory", 240);
    jni_set_field_str(info, "language", "en");
    jni_set_field_str(info, "locale", "en_US");
    return info;
}

static bool call(const char *cls, const char *name, const char *sig, ...) {
    // the arguments are all ints or objects here
    va_list ap;
    va_start(ap, sig);
    int a0 = 0, a1 = 0;
    void *p0 = NULL;
    const char *args = sig + 1;
    bool ok;
    if (args[0] == ')') ok = jni_call_static(cls, name, sig, NULL);
    else if (args[0] == 'L') { p0 = va_arg(ap, void *); ok = jni_call_static(cls, name, sig, NULL, p0); }
    else if (args[0] == 'I' && args[1] == 'I') { a0 = va_arg(ap, int); a1 = va_arg(ap, int); ok = jni_call_static(cls, name, sig, NULL, a0, a1); }
    else { a0 = va_arg(ap, int); ok = jni_call_static(cls, name, sig, NULL, a0); }
    va_end(ap);
    return ok;
}

// Android's order, read in the game's Java code (BGOGLESRenderer, ScorpioOGLESRenderer):
//   onSurfaceCreated: BGCoreJNIBridge.init(info) and OGLESInit(w, h); onSurfaceChanged: OGLESResize(w, h)
//   first frame: ScorpioJNI.start() -> init(meta-data), then LifecycleOnCreate
//   four frames after the surface appeared: OGLESInit again (textures are rebuilt), BGCoreJNIBridge.resume,
//   then ScorpioJNI_Instance.onResume(true): LifecycleStart(true), LifecycleResume(true)
//   every frame after that: OGLESRender
static void stage_from_log(const char *line);
static void saving_from_log(const char *line);
bool game_start(void) {
    java_game_log = stage_from_log;
    bionic_game_log = saving_from_log;
    java_first_volumes(g_setup.init_meta);
    languages_check();                           // (before the game reads which one is set)
    int w = g_setup.width, h = g_setup.height;
    jni_push_frame();
    jobject info = make_android_info();
    LOGI("game", "start: BGCoreJNIBridge.init, OGLESInit %dx%d, OGLESResize", w, h);
    bool ok = call(BRIDGE, "init", "(Lcom/bight/android/app/BGAndroidInfo;)V", info);
    jni_pop_frame();
    if (!ok) return false;
    call(BRIDGE, "OGLESInit", "(II)V", w, h);
    call(BRIDGE, "OGLESResize", "(II)V", w, h);

    LOGI("game", "start: ScorpioJNI.init (%zu bytes of settings), LifecycleOnCreate", strlen(g_setup.init_meta ? g_setup.init_meta : ""));
    jni_push_frame();
    jstring meta = jni_new_string(g_setup.init_meta ? g_setup.init_meta : "");
    ok = call(SCORPIO, "init", "(Ljava/lang/String;)V", meta);
    jni_pop_frame();
    if (!ok) return false;
    call(SCORPIO, "LifecycleOnCreate", "()V");

    LOGI("game", "start: OGLESInit, BGCoreJNIBridge.resume, LifecycleStart, LifecycleResume");
    call(BRIDGE, "OGLESInit", "(II)V", w, h);
    call(BRIDGE, "resume", "()V");
    call(SCORPIO, "LifecycleStart", "(Z)V", 1);
    call(SCORPIO, "LifecycleResume", "(Z)V", 1);
    call(SCORPIO, "LifecycleOnWindowFocusGained", "()V");   // the activity's window gets focus after onResume
    java_set_threads_complete(true);
    java_pref_set("tsto-vita.started-once", "1");
    LOGI("game", "start: done");
    return true;
}

int game_width(void) { return g_setup.width; }
int game_height(void) { return g_setup.height; }
void game_settings(const char *when) {
    const bool fast = settings_number("performance", 1) != 0, was_fast = pace_is_fast();
    const int size = size_chosen(), was_size = size_now();
    pace_fast(fast);
    pace_steady(settings_number("steady-30", 0) != 0);
    size_want(size);
    if (!when) return;
    char wrong[120] = "";
    if (was_fast != fast) snprintf(wrong, sizeof wrong, "; performance mode was %s", was_fast ? "on" : "off");
    if (was_size >= 0 && was_size != size) snprintf(wrong + strlen(wrong), sizeof wrong - strlen(wrong), "; the buttons had %d %%", (int)(size_factor(was_size) * 100 + 0.5f));
    LOGI("settings", "%s: performance mode %s, %s, %sthe game's buttons %d %%%s%s", when, pace_is_fast() ? "on" : "off", settings_number("steady-30", 0) ? "a steady 30 fps" : "up to 60 fps", settings_number("squeezed-pictures", 0) ? "compressed pictures, " : "", (int)(size_factor(size) * 100 + 0.5f), wrong, *wrong ? ": set right" : "");
}
static volatile GameStage g_stage;
GameStage game_stage(void) { return g_stage; }
static int g_saving;                             // saves that are under way
static void saving_from_log(const char *line) {
    if (!strncmp(line, "Server save on thread!", 22)) __atomic_add_fetch(&g_saving, 1, __ATOMIC_RELAXED);
    else if (!strncmp(line, "Server save Done!", 17) && __atomic_load_n(&g_saving, __ATOMIC_RELAXED) > 0) __atomic_sub_fetch(&g_saving, 1, __ATOMIC_RELAXED);
}
static void stage_from_log(const char *line) {   // "... SetNextState <GameState_InGame> from <GameState>"
    const char *p = strstr(line, "SetNextState <");
    if (!p) return;
    p += 14;
    if (!strncmp(p, "LoadingState>", 13)) { album_rest(true); rf_give_way(); }                              // (home from the friends' map the whole town is loaded once more)
    else if (!strncmp(p, "GameState_InGame>", 17)) { album_rest(false); if (town_saves()) in_order_loaded(); }
    else if (!strncmp(p, "LoadGameTaskList>", 17) && town_saves()) in_order_home();
    if (!strncmp(p, "FrontEndState_TapToContinue>", 28)) g_stage = GAME_TITLE;
    else if (!strncmp(p, "LoadGameTaskList>", 17)) g_stage = GAME_LOADS;
    else if (!strncmp(p, "GameState_InGame>", 17)) g_stage = GAME_IN_TOWN;
}

bool game_goes_on(void) {
    static uint64_t next;
    static bool down;
    if (towns_wanted()) return false;
    uint64_t now = plat_ms();
    if (down) { game_touch(2, 0, g_setup.width / 2, g_setup.height / 2); down = false; next = now + 1500; }
    else if (g_stage == GAME_TITLE && now >= next) { game_touch(0, 0, g_setup.width / 2, g_setup.height / 2); down = true; }
    return true;
}

void game_frame(void) {
    const uint64_t begun = plat_us();
    scripts_new_frame();
    values_new_frame();
    signatures_new_frame();
    checks_new_frame();
    order_new_frame();
    buildings_new_frame();
    visits_new_frame();
    squares_new_frame();
    speed_new_frame();
    missions_new_frame();
    unseen_frame();
    view_new_frame();
    pictures_new_frame();
    jni_push_frame();
    int video = java_take_video_answer();         // a video the game asked for has ended (java_side.c)
    if (video >= 0) jni_call_static(SCORPIO, "videoCompleteCallback", "(Z)V", NULL, video);
    if (java_take_write_question()) jni_call_static(SCORPIO, "WriteExternalStoragePermissionResult", "(Z)V", NULL, 1);
    const int shared = java_take_share_answer();
    if (shared) jni_call_static(SCORPIO, "ShareImageActivityResult", "(I)V", NULL, shared);
    size_frame();
    pause_mark();
    jni_call_static(BRIDGE, "OGLESRender", "()V", NULL);
    jni_pop_frame();
    pace_worked((uint32_t)(plat_us() - begun));
}

// Touch, as SimpsonsActivity.onTouch sends it: pointerPressed(x, y, id), pointerReleased(x, y, id) and
// pointerMoved(x, y, previous x, previous y, id). Which moves are told, and where a finger goes up: touch_as_told() in touch.c.

// The title screen offers a login with an EA account (the box at the bottom left). Those servers are gone, and the form
// behind it leads nowhere. So until the game has asked for the town, a tap on that box counts as a tap in the middle of
// the screen: "play anonymously", as it says at the bottom right.
static bool on_login_box(int x, int y) { return !town_in_play() && x < 215 && y > g_setup.height - 64; }

void game_touch(int action, int id, int x, int y) {
    int was_x, was_y;
    saves_busy();
    if (on_login_box(x, y)) { x = g_setup.width / 2; y = g_setup.height / 2; }
    jni_push_frame();
    if (!action && touch_was_down(id, &was_x, &was_y)) jni_call_static(BRIDGE, "pointerReleased", "(III)V", NULL, was_x, was_y, id);
    if (!touch_as_told(action, id, &x, &y, &was_x, &was_y)) { jni_pop_frame(); return; }
    if (action == 1) jni_call_static(BRIDGE, "pointerMoved", "(IIIII)V", NULL, x, y, was_x, was_y, id);
    else jni_call_static(BRIDGE, action ? "pointerReleased" : "pointerPressed", "(III)V", NULL, x, y, id);
    jni_pop_frame();
}

// The game knows its fingers by their places. One that goes up where there is none makes it forget them all
void game_forget_fingers(void) {
    jni_push_frame();
    jni_call_static(BRIDGE, "pointerReleased", "(III)V", NULL, -100, -100, 9);
    jni_pop_frame();
}

// The back button of a phone (KEYCODE_BACK)
void game_back(void) {
    jni_push_frame();
    jni_call_static(BRIDGE, "keyPressed", "(I)V", NULL, 4);
    jni_call_static(BRIDGE, "keyReleased", "(I)V", NULL, 4);
    jni_pop_frame();
}

// Android's onLowMemory
void game_memory_is_low(void) {
    jni_push_frame();
    jni_call_static(SCORPIO, "LifecycleOnLowMemory", "()V", NULL);
    jni_pop_frame();
}

// The game throws away then what it doesn't show at that moment, and reads it again when it is wanted. (Up to 0.4.4 it was told at 12 MB, every 20 seconds: the biggest
// town stays at 9 to 12 MB for good, so pictures went and came all the time.) So: only when it is really little, and again only if it got less since, or after a while.
void game_watch_memory(void) {
    enum { LITTLE = 9 << 20, LESS = 2 << 20, LOOK_MS = 2000, AGAIN_MS = 20000, ANYWAY_MS = 180000 };
    static uint64_t next, told;
    static size_t then;                          // so much was left when it was told
    const uint64_t now = plat_ms();
    if (now < next) return;
    next = now + LOOK_MS;
    const size_t left = spare_left();
    if (left > LITTLE || game_stage() != GAME_IN_TOWN) return;
    if (told && now < told + ANYWAY_MS && left + LESS > then) return;
    spare_runs_short();
    game_memory_is_low();
    told = now;
    then = left;
    next = now + AGAIN_MS;
    LOGI("game", "memory is low (%u KB left for the graphics): the game was told", (unsigned)(left >> 10));
}

// The phone's pause, in the phone's order (BGActivity.processPaused; Untapped confirmed that this is
// what makes the game upload the town and give its token back with deleteToken).
void game_pause(void) {
    LOGI("game", "pause");
    jni_push_frame();
    jni_call_static(SCORPIO, "LifecyclePause", "()V", NULL);
    jni_call_static(SCORPIO, "LifecycleStop", "()V", NULL);
    jni_call_static(BRIDGE, "pause", "()V", NULL);
    jni_call_static(SCORPIO, "LifecycleApplicationPause", "()V", NULL);
    java_nimble_lifecycle("suspend");
    jni_pop_frame();
}

// Before the app closes: the game saves when it is paused (its own threads do the work) and sends the town to the built-in server.
// When a save was still under way, up to 0.4.7 the end of that one was taken for the end of the last one, and the app could close while the last one was being written: what was done
// since the one before was lost then. So first the old one is waited for, then the last one until the game has its answer as well.
bool game_save_and_pause(void) {
    enum { STEP_MS = 50, WAIT_MS = 10000, LAST_MS = 15000 };
    for (int ms = 0; ms < WAIT_MS && __atomic_load_n(&g_saving, __ATOMIC_RELAXED); ms += STEP_MS) plat_sleep_ms(STEP_MS);
    saves_closing();
    const unsigned saves = town_saves();
    game_pause();
    if (!town_in_play()) return true;
    for (int ms = 0; ms < LAST_MS && (town_saves() == saves || __atomic_load_n(&g_saving, __ATOMIC_RELAXED)); ms += STEP_MS) plat_sleep_ms(STEP_MS);
    return town_saves() != saves;
}

