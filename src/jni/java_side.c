// The answers the fake Java side gives the game: what the APK's Java code (com.ea.simpsons.*,
// com.bight.*, EA's Nimble SDK) would have returned on a phone. Each answer was checked against the
// game's own Java code (tools/dump_methods.py reads the user's APK) or, where noted, against what
// Untapped (MIT, github.com/akajimmy/tsto-untapped) learned running the same game.
//
// Anything the game asks that is not answered here is logged once with its class, name and
// signature ("has no answer yet") and returns 0/null: that log line is the to-do list.
#include "jni.h"
#include "java_side.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../core/safely.h"
#include "../core/work.h"
#include "../gfx/gl_vita.h"
#include "../platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define ARGS jobject self, const jvalue *a, struct JMethod *m
#define UNUSED_ARGS (void)self; (void)a; (void)m
static jvalue V_INT(jint i) { jvalue v = { .j = 0 }; v.i = i; return v; }
static jvalue V_BOOL(bool b) { jvalue v = { .j = 0 }; v.z = b; return v; }
static jvalue V_LONG(jlong j) { jvalue v; v.j = j; return v; }
static jvalue V_FLOAT(float f) { jvalue v = { .j = 0 }; v.f = f; return v; }
static jvalue V_OBJ(jobject o) { jvalue v = { .j = 0 }; v.l = o; return v; }
static jvalue V_STR(const char *s) { return V_OBJ(jni_new_string(s)); }
static const char *arg_str(const jvalue *a, int i) { const char *s = jni_string_utf(a[i].l); return s ? s : ""; }

// ---- settings the rest of the app gives us ----------------------------------------------------------
static JavaConfig g_cfg;
void java_configure(const JavaConfig *c) { g_cfg = *c; }

// ---- preferences (Android's SharedPreferences), kept in a file ------------------------------------------
// One "key<TAB>value" per line; tabs, newlines and backslashes in values are escaped.
typedef struct Pref { char *key, *value; struct Pref *next; } Pref;
static Pref *g_prefs;
static pthread_mutex_t g_pref_mtx = PTHREAD_MUTEX_INITIALIZER;
static char g_pref_path[256];

static void pref_save_locked(void) {
    Safely s;
    FILE *f = safely_begin(&s, g_pref_path);
    if (!f) { LOGW("prefs", "cannot write %s", g_pref_path); return; }
    for (Pref *p = g_prefs; p; p = p->next) {
        fputs(p->key, f);
        fputc('\t', f);
        for (const char *c = p->value; *c; c++) {
            if (*c == '\n') fputs("\\n", f);
            else if (*c == '\t') fputs("\\t", f);
            else if (*c == '\\') fputs("\\\\", f);
            else fputc(*c, f);
        }
        fputc('\n', f);
    }
    if (!safely_end(&s)) LOGW("prefs", "cannot write %s (memory card full?)", g_pref_path);
}

static void pref_set_locked(const char *key, const char *value) {
    for (Pref *p = g_prefs; p; p = p->next) {
        if (!strcmp(p->key, key)) {
            if (value && !strcmp(p->value, value)) return;
            free(p->value);
            p->value = strdup(value ? value : "");
            return;
        }
    }
    Pref *p = calloc(1, sizeof *p);
    p->key = strdup(key);
    p->value = strdup(value ? value : "");
    p->next = g_prefs;
    g_prefs = p;
}

static void prefs_load(void) {
    snprintf(g_pref_path, sizeof g_pref_path, "%s/prefs.txt", plat_data_dir());
    FILE *f = safely_read(g_pref_path);
    if (!f) return;
    char line[4096];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        char *tab = strchr(line, '\t');
        if (!tab) continue;
        *tab = 0;
        char *v = tab + 1, *o = v;
        for (char *c = v; *c && *c != '\n'; c++) {
            if (*c == '\\' && c[1]) { c++; *o++ = *c == 'n' ? '\n' : *c == 't' ? '\t' : *c; }
            else *o++ = *c;
        }
        *o = 0;
        pref_set_locked(line, v);
        n++;
    }
    fclose(f);
    LOGI("prefs", "%d saved settings loaded", n);
}

const char *java_pref_get(const char *key) {       // the returned text stays valid until it is changed
    pthread_mutex_lock(&g_pref_mtx);
    const char *v = NULL;
    for (Pref *p = g_prefs; p; p = p->next) if (!strcmp(p->key, key)) { v = p->value; break; }
    pthread_mutex_unlock(&g_pref_mtx);
    return v;
}
void java_pref_set(const char *key, const char *value) {
    pthread_mutex_lock(&g_pref_mtx);
    pref_set_locked(key, value);
    pref_save_locked();
    pthread_mutex_unlock(&g_pref_mtx);
}
static void java_pref_remove(const char *key) {
    pthread_mutex_lock(&g_pref_mtx);
    for (Pref **pp = &g_prefs; *pp; pp = &(*pp)->next) {
        if (!strcmp((*pp)->key, key)) {
            Pref *p = *pp;
            *pp = p->next;
            free(p->key); free(p->value); free(p);
            pref_save_locked();
            break;
        }
    }
    pthread_mutex_unlock(&g_pref_mtx);
}

// An id made once and kept (Android's device ids are stable too).
static const char *stable_id(const char *key, bool uuid_form) {
    const char *v = java_pref_get(key);
    if (v && *v) return v;
    unsigned char r[16];
    plat_random(r, sizeof r);
    char buf[40];
    if (uuid_form) {
        r[6] = (unsigned char)((r[6] & 0x0f) | 0x40);
        r[8] = (unsigned char)((r[8] & 0x3f) | 0x80);
        snprintf(buf, sizeof buf, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                 r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    } else {
        snprintf(buf, sizeof buf, "%02x%02x%02x%02x%02x%02x%02x%02x", r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7]);
    }
    java_pref_set(key, buf);
    return java_pref_get(key);
}

// ---- time ----------------------------------------------------------------------------------------------------
// The game's clock (moved by the timer settings) is the one Java's Calendar would show.
static jlong g_start_ms = -1;
static jlong now_ms(void) { return bionic_now_us() / 1000; }

static jvalue j_get_start_time(ARGS) { UNUSED_ARGS; if (g_start_ms < 0) g_start_ms = now_ms(); return V_LONG(g_start_ms); }
static jvalue j_get_uptime(ARGS) { UNUSED_ARGS; if (g_start_ms < 0) g_start_ms = now_ms(); return V_INT((jint)(now_ms() - g_start_ms)); }

// ---- files ------------------------------------------------------------------------------------------------------
// "A method that does something must do it, not claim it" (Untapped's notes): mkdir really makes the folder.
// The game asks for its save folder twice before it touches a save, that is, in every save, in the middle of play. Making a
// path costs a look-up on the card for every folder in it and one more to be sure, 50 ms in all, so that one is made only once.
static volatile bool g_save_folder;

static jvalue j_mkdir(ARGS) {
    UNUSED_ARGS;
    char host[512];
    bionic_path(arg_str(a, 0), host, sizeof host);
    size_t n = strlen(host);
    bool save = n > 11 && !strcmp(host + n - 11, "/files/save");
    if (save && g_save_folder) return V_BOOL(true);
    bionic_file_changed(host);
    uint64_t begun = work_begin();
    // make every missing parent too, as File.mkdirs() would
    for (char *p = host + 1; *p; p++) {
        if (*p == '/') { *p = 0; mkdir(host, 0777); *p = '/'; }
    }
    struct stat st;
    bool ok = mkdir(host, 0777) == 0 || (stat(host, &st) == 0 && S_ISDIR(st.st_mode));
    if (ok && save) g_save_folder = true;
    work_end(WORK_FILES, begun, 0);
    LOGD("java", "mkdir %s: %s", arg_str(a, 0), ok ? "ok" : "failed");
    return V_BOOL(ok);
}
static jvalue j_rmdir(ARGS) {
    UNUSED_ARGS;
    char host[512];
    bionic_path(arg_str(a, 0), host, sizeof host);
    g_save_folder = false;
    return V_BOOL(bionic_remove_folder(host));
}

// ---- preferences ---------------------------------------------------------------------------------------------------
static jvalue j_get_pref(ARGS) { UNUSED_ARGS; const char *v = java_pref_get(arg_str(a, 0)); return v ? V_STR(v) : V_OBJ(NULL); }
static jvalue j_set_pref(ARGS) { UNUSED_ARGS; java_pref_set(arg_str(a, 0), arg_str(a, 1)); return V_INT(0); }
static jvalue j_remove_pref(ARGS) { UNUSED_ARGS; java_pref_remove(arg_str(a, 0)); return V_INT(0); }
static jvalue j_get_bool_pref(ARGS) {
    UNUSED_ARGS;
    const char *v = java_pref_get(arg_str(a, 0));
    return V_BOOL(v && (!strcmp(v, "true") || !strcmp(v, "1")));
}
static jvalue j_get_int_pref(ARGS) { UNUSED_ARGS; const char *v = java_pref_get(arg_str(a, 0)); return V_INT(v ? atoi(v) : 0); }
static jvalue j_get_float_pref(ARGS) { UNUSED_ARGS; const char *v = java_pref_get(arg_str(a, 0)); return V_FLOAT(v ? (float)atof(v) : 0.0f); }

// The game's volumes. It asks for play_music, slider_music, play_sfx and slider_sfx when it starts, and what isn't there is 0:
// silence. On a phone SimpsonsActivity.doOnCreate stores the manifest's SliderMusic and SliderSFX on the first start, with
// the same function that the game calls when its own sliders move. (Up to 0.2.6 neither was here, and nothing could be heard.)
static void set_volumes(float music, float sfx) {
    char v[16];
    java_pref_set("play_music", music > 0 ? "true" : "false");
    snprintf(v, sizeof v, "%.3f", music > 0 ? (double)music : 0.0);
    java_pref_set("slider_music", v);
    java_pref_set("play_sfx", sfx > 0 ? "true" : "false");
    snprintf(v, sizeof v, "%.3f", sfx > 0 ? (double)sfx : 0.0);
    java_pref_set("slider_sfx", v);
}
static jvalue j_set_volumes(ARGS) { UNUSED_ARGS; set_volumes(a[0].f, a[1].f); return V_INT(0); }
static float setting(const char *meta, const char *name, float otherwise) {
    const char *p = meta ? strstr(meta, name) : NULL;                        // "SliderMusic=0.5"
    return p ? (float)atof(p + strlen(name)) : otherwise;
}
void java_first_volumes(const char *init_meta) {
    if (java_pref_get("slider_music") && java_pref_get("slider_sfx")) return;
    float music = setting(init_meta, "SliderMusic=", 0.5f), sfx = setting(init_meta, "SliderSFX=", 1.0f);
    set_volumes(music, sfx);
    LOGI("java", "the first volumes: music %.2f, sounds %.2f", (double)music, (double)sfx);
}

// ---- texts and ids ----------------------------------------------------------------------------------------------------
static jvalue j_package_name(ARGS) { UNUSED_ARGS; return V_STR(BIONIC_PACKAGE); }
static jvalue j_language(ARGS) { UNUSED_ARGS; return V_STR(g_cfg.language[0] ? g_cfg.language : "en"); }
static jvalue j_country(ARGS) { UNUSED_ARGS; return V_STR(g_cfg.country[0] ? g_cfg.country : "US"); }
static jvalue j_uuid(ARGS) {                      // Java's UUID.randomUUID(): a new one every call
    UNUSED_ARGS;
    unsigned char r[16];
    plat_random(r, sizeof r);
    r[6] = (unsigned char)((r[6] & 0x0f) | 0x40);
    r[8] = (unsigned char)((r[8] & 0x3f) | 0x80);
    char buf[40];
    snprintf(buf, sizeof buf, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
    return V_STR(buf);
}
static jvalue j_android_id(ARGS) { UNUSED_ARGS; return V_STR(stable_id("tsto-vita.android-id", false)); }
static jvalue j_device_uuid(ARGS) { UNUSED_ARGS; return V_STR(stable_id("tsto-vita.device-id", true)); }
static jvalue j_wifi(ARGS) { UNUSED_ARGS; return V_STR("WIFI"); }
static jvalue j_empty(ARGS) { UNUSED_ARGS; return V_STR(""); }
static jvalue j_true(ARGS) { UNUSED_ARGS; return V_BOOL(true); }
static jvalue j_false(ARGS) { UNUSED_ARGS; return V_BOOL(false); }
static jvalue j_zero(ARGS) { UNUSED_ARGS; return V_INT(0); }
static jvalue j_nothing(ARGS) { UNUSED_ARGS; return V_INT(0); }
static jvalue j_volume(ARGS) { UNUSED_ARGS; return V_FLOAT(1.0f); }
static jvalue j_disk_space(ARGS) {
    UNUSED_ARGS;
    uint64_t total = 0, avail = 0;
    char host[256];
    bionic_path(BIONIC_FILES_DIR, host, sizeof host);
    if (!plat_disk_space(host, &total, &avail)) avail = 4ull << 30;
    return V_LONG((jlong)avail);
}

// The game wants a web page opened (its error screens' "more info" link, say): which page tells what the
// game is showing, so it is a warning in the log. Nothing is opened.
static jvalue j_browser(ARGS) {
    UNUSED_ARGS;
    LOGW("java", "the game wants to open a web page (not opened): %s", arg_str(a, 0));
    return V_INT(0);
}

// "Yes" to the game's own "Do you want to leave the game?": the phone's app goes away. (Up to 0.4.8 nothing happened.)
static bool g_leaves;
static jvalue j_leave(ARGS) {
    UNUSED_ARGS;
    __atomic_store_n(&g_leaves, true, __ATOMIC_RELAXED);
    return V_INT(0);
}
bool java_wants_to_leave(void) { return __atomic_load_n(&g_leaves, __ATOMIC_RELAXED); }

// Cutscene videos (the intro of a new town, a few quests). The game asks for one, then draws nothing until
// Java says it has ended: ScorpioJNI.videoCompleteCallback(true), which also lets the quest go on (Untapped's
// notes, docs/CODE-MAP.md). There is no video player here yet, so every video ends at once, as Java does
// with a file it cannot play. The answer waits for the next frame (game.c): the game is still inside its
// own call here.
static int g_video_answer = -1;                   // -1 none, else the "completed" to give
static jvalue j_display_video(ARGS) {
    UNUSED_ARGS;
    LOGI("java", "video \"%s\" skipped (no video player yet)", arg_str(a, 0));
    g_video_answer = 1;
    return V_INT(0);
}
// Before it takes a picture of the town the game asks Android whether it may write it, and waits for the answer under its loading
// picture. There is nobody to ask here: the answer is yes, at the next frame, as Java's comes later too.
static jvalue j_screenshot(ARGS) {
    UNUSED_ARGS;
    char host[400];
    bionic_path(arg_str(a, 0), host, sizeof host);
    gl_save_screen(host);
    bionic_file_changed(host);      // the game reads it with its own fopen, which keeps track of what there is
    return V_INT(0);
}

// "Save" on the finished picture of the town. Android copies it among the phone's pictures; here it goes into photos/ in our folder and, if
// the Vita takes it, into its Photos app. The game shows "Saving to device..." until it is told how that went: 1 done, 3 failed.
static int g_shared;
static jvalue j_share_image(ARGS) {
    UNUSED_ARGS;
    char from[400], to[500];
    bionic_path(arg_str(a, 0), from, sizeof from);
    const time_t now = time(NULL);
    const struct tm *t = localtime(&now);
    snprintf(to, sizeof to, "%s/photos", plat_data_dir());
    mkdir(to, 0777);
    const size_t dir = strlen(to);
    snprintf(to + dir, sizeof to - dir, "/Springfield-%04d-%02d-%02d--%02d-%02d-%02d.png", t ? t->tm_year + 1900 : 0, t ? t->tm_mon + 1 : 0,
             t ? t->tm_mday : 0, t ? t->tm_hour : 0, t ? t->tm_min : 0, t ? t->tm_sec : 0);
    FILE *in = fopen(from, "rb"), *out = in ? fopen(to, "wb") : NULL;
    bool ok = out != NULL;
    static char block[64 * 1024];
    for (size_t n; ok && (n = fread(block, 1, sizeof block, in)) > 0;) ok = fwrite(block, 1, n, out) == n;
    if (in) { ok = ok && !ferror(in); fclose(in); }
    if (out) ok = !fclose(out) && ok;
    if (ok) {
        LOGI("java", "the picture of the town is %s", to);
        plat_photo_export(to);
    } else {
        LOGW("java", "the picture of the town could not be saved to %s", to);
        if (out) unlink(to);
    }
    g_shared = ok ? 1 : 3;
    return V_INT(0);
}
int java_take_share_answer(void) { const int r = g_shared; g_shared = 0; return r; }

static bool g_may_write_asked;
static jvalue j_may_write(ARGS) { UNUSED_ARGS; g_may_write_asked = true; return V_INT(0); }
bool java_take_write_question(void) { const bool asked = g_may_write_asked; g_may_write_asked = false; return asked; }
static jvalue j_stop_video(ARGS) { UNUSED_ARGS; if (g_video_answer >= 0) g_video_answer = a[0].z; return V_INT(0); }
int java_take_video_answer(void) { int v = g_video_answer; g_video_answer = -1; return v; }

// The game's own debug output through Java (DBGPRINTLN and friends)
static jvalue j_log(ARGS) {
    UNUSED_ARGS;
    for (int i = 0; i < m->nargs; i++) {
        const char *s = jni_string_utf(a[i].l);
        if (s && m->argt[i] == 'L') LOGI("java-log", "%.400s", s);
    }
    return V_INT(0);
}

void (*java_game_log)(const char *line);

// The game's own log, when patches_game_log() switched it on: AppCenterJava.Log(String)
static jvalue j_game_log(ARGS) {
    UNUSED_ARGS;
    const char *s = arg_str(a, 0);
    size_t n = strlen(s);
    while (n && (s[n - 1] == '\n' || s[n - 1] == '\r')) n--;
    LOGI("game", "%.*s", (int)(n < 400 ? n : 400), s);
    if (java_game_log) java_game_log(s);
    return V_INT(0);
}

// The game asks Java to show its "no network" message: what it passes says why, so it is a warning
static jvalue j_net_error(ARGS) {
    UNUSED_ARGS;
    char text[400] = "";
    size_t n = 0;
    for (int i = 0; i < m->nargs && n < sizeof text - 2; i++) {
        const char *s = m->argt[i] == 'L' ? jni_string_utf(a[i].l) : NULL;
        if (s) n += (size_t)snprintf(text + n, sizeof text - n, "%s%s", n ? " | " : "", s);
        else if (m->argt[i] == 'I' || m->argt[i] == 'Z') n += (size_t)snprintf(text + n, sizeof text - n, "%s%d", n ? " | " : "", a[i].i);
    }
    if (n > sizeof text - 1) text[sizeof text - 1] = 0;
    LOGW("java", "the game shows its \"no network\" message (%s)", text);
    return V_INT(0);
}

// ---- the activity (SimpsonsActivity / BGActivity) -------------------------------------------------------------------
// /proc/meminfo's first two lines: MemTotal and MemFree, in bytes. The Vita gives a game about 512 MB.
static jvalue j_mem_total(ARGS) { UNUSED_ARGS; return V_LONG(512LL << 20); }
static jvalue j_mem_free(ARGS) { UNUSED_ARGS; return V_LONG(256LL << 20); }
// mbJavaThreadsComplete: on a phone the activity's asset-copying threads finish a moment after start-up,
// so the game finds them busy during ScorpioJNI.init and finished later. Answering "finished" from the
// first question makes the game run a one-shot (its font and menu set-up) before LifecycleStart has
// prepared it, and it never comes back: game.c says when the phone's threads would be done.
static volatile bool g_threads_complete;
void java_set_threads_complete(bool done) { g_threads_complete = done; }
static jvalue j_threads_complete(ARGS) { UNUSED_ARGS; return V_BOOL(g_threads_complete); }
// mbFirstRun: true on the first start after installing (then the game sets itself up)
static jvalue j_first_run(ARGS) {
    UNUSED_ARGS;
    bool first = java_pref_get("tsto-vita.started-once") == NULL;
    return V_BOOL(first);
}
// Java's language check: remembers the last language in a preference and says whether it changed
static jvalue j_language_changed(ARGS) {
    UNUSED_ARGS;
    const char *lang = arg_str(a, 0), *last = java_pref_get("last_language");
    if (last && !strcmp(last, lang)) return V_BOOL(false);
    java_pref_set("last_language", lang);
    return V_BOOL(true);
}

// ---- class loading (libraries look classes up through a ClassLoader object they keep) -----------------------
static jobject g_class_loader;
static jvalue j_get_class_loader(ARGS) {
    UNUSED_ARGS;
    if (!g_class_loader) {
        g_class_loader = jni_new_object("java/lang/ClassLoader");
        g_class_loader->permanent = true;
    }
    return V_OBJ(g_class_loader);
}
static jvalue j_load_class(ARGS) { UNUSED_ARGS; return V_OBJ(jni_find_class(arg_str(a, 0))); }

// ---- java.lang.String --------------------------------------------------------------------------------------------------
static jvalue s_get_bytes(ARGS) {
    UNUSED_ARGS;
    const char *s = jni_string_utf(self);
    return V_OBJ(s ? jni_new_byte_array(s, (int)strlen(s)) : NULL);
}
static jvalue s_to_string(ARGS) { UNUSED_ARGS; return V_OBJ(self); }
static jvalue s_length(ARGS) { UNUSED_ARGS; const char *s = jni_string_utf(self); return V_INT(s ? (jint)strlen(s) : 0); }
// String(byte[]) / String(byte[], charset) / ScorpioJavaUtils.CreateNewStringUTFSafe(byte[])
static jvalue s_new_from_bytes(ARGS) {            // String(byte[]) / String(byte[], charset)
    UNUSED_ARGS;
    jobject arr = a[0].l;
    if (!jni_is_ours(arr) || arr->kind != JK_ARRAY) return V_OBJ(NULL);
    char *tmp = malloc((size_t)arr->count + 1);
    memcpy(tmp, arr->data, (size_t)arr->count);
    tmp[arr->count] = 0;
    jvalue r = V_STR(tmp);
    free(tmp);
    return r;
}

// ---- the table --------------------------------------------------------------------------------------------------------
// cls NULL: any class; sig NULL: any signature.
#define SCORPIO "com/ea/simpsons/ScorpioJNI"
#define UTILS "com/ea/simpsons/ScorpioJavaUtils"
#define JNIIF "com/bight/android/jni/JNIInterface"
#define ACTIVITY "com/ea/simpsons/SimpsonsActivity"
static const JavaMethodDef g_methods[] = {
    {SCORPIO, "GetStartTime", "()J", j_get_start_time},
    {SCORPIO, "GetUptime", "()I", j_get_uptime},
    {SCORPIO, "getPackageName", "()Ljava/lang/String;", j_package_name},
    {SCORPIO, "getIsNimbleSynergyDataAvailable", "()Z", j_true},        // Untapped: else the town reloads forever
    {SCORPIO, "getHorizontalMargin", "()I", j_zero},                    // no screen cut-outs
    {UTILS, "triggerBrowserWithURL", NULL, j_browser},
    {ACTIVITY, "pressBackButton", "()V", j_leave},
    {SCORPIO, "getSystemAudioLevel", "()F", j_volume},
    {SCORPIO, "getLimitAdTracking", "()Z", j_true},
    {SCORPIO, "getCurrentAndroidId", "()Ljava/lang/String;", j_android_id},
    {SCORPIO, "getCurrentEADeviceId", "()Ljava/lang/String;", j_device_uuid},
    {SCORPIO, "getCurrentAdvertisingId", "()Ljava/lang/String;", j_empty},
    {SCORPIO, "getCurrentMacHash", "()Ljava/lang/String;", j_empty},
    {SCORPIO, "getFacebookAttributionId", "()Ljava/lang/String;", j_empty},
    {SCORPIO, "getSynergyAppName", "()Ljava/lang/String;", j_empty},
    {SCORPIO, "getOverrideSynergyId", "()Ljava/lang/String;", j_empty},
    {SCORPIO, "SetSleepEnabled", "(Z)V", j_nothing},
    {SCORPIO, "setNimbleTrackingEnabled", "(Z)V", j_nothing},
    {SCORPIO, "registerForRemoteNotifications", "(I)V", j_nothing},
    {SCORPIO, "unregisterForRemoteNotifications", "()V", j_nothing},
    {SCORPIO, "sendSynergyTelemetryEvent", NULL, j_nothing},
    {SCORPIO, "requestWriteExternalStoragePermission", "()V", j_may_write},
    {SCORPIO, "updateNimbleSynergyUIDOverride", "(Ljava/lang/String;)V", j_nothing},   // no other Nimble to tell
    {"com/ea/simpsons/facebook/AndroidFacebookManager", "iIsTokenValid", "()Z", j_false},   // no Facebook

    {UTILS, "getSharedPreference", "(Ljava/lang/String;)Ljava/lang/String;", j_get_pref},
    {UTILS, "setSharedPreference", "(Ljava/lang/String;Ljava/lang/String;)V", j_set_pref},
    {UTILS, "removeSharedPreference", "(Ljava/lang/String;)V", j_remove_pref},
    {UTILS, "getBooleanPreference", "(Ljava/lang/String;)Z", j_get_bool_pref},
    {UTILS, "getIntPreference", "(Ljava/lang/String;)I", j_get_int_pref},
    {UTILS, "getFloatPreference", "(Ljava/lang/String;)F", j_get_float_pref},
    {UTILS, "setAppDefaultLevels", "(FF)V", j_set_volumes},
    {UTILS, "getLanguage", "()Ljava/lang/String;", j_language},
    {UTILS, "getTelephonyCountryCode", "()Ljava/lang/String;", j_country},
    {UTILS, "getUUID", "()Ljava/lang/String;", j_uuid},
    {UTILS, "getAndroidID", "()Ljava/lang/String;", j_android_id},
    {UTILS, "getDeviceID", "()Ljava/lang/String;", j_device_uuid},
    {UTILS, "getUniqueDeviceID", "()Ljava/lang/String;", j_device_uuid},
    {UTILS, "isOtherMusicPlaying", "()Z", j_false},
    {UTILS, "isDebugBuild", "()Z", j_false},
    {UTILS, "isFirstGenKindle", "()Z", j_false},
    {UTILS, "isPlayingVideo", "()Z", j_false},
    {UTILS, "getAudioFocus", "()Z", j_true},
    {UTILS, "getUsageSharing", "()Z", j_false},
    {UTILS, "setUsageSharing", "(Z)V", j_nothing},
    {UTILS, "DBGPRINTLN", "(Ljava/lang/String;)V", j_log},
    {UTILS, "setRequiredDiskSpace", "(J)V", j_nothing},
    {UTILS, "disableDisplayThrottle", "()V", j_nothing},
    {UTILS, "setHasLanguageChanged", "(Ljava/lang/String;)Z", j_language_changed},
    {UTILS, "CreateNewStringUTFSafe", "([B)Ljava/lang/String;", s_new_from_bytes},
    {UTILS, "displayVideo", "(Ljava/lang/String;I)V", j_display_video},
    {UTILS, "stopVideoIfPlaying", "(Z)V", j_stop_video},
    {UTILS, "clearPreviousVideo", "()V", j_nothing},
    {UTILS, "showNetworkUnavailableError", NULL, j_net_error},
    {UTILS, "enableDisplayThrottle", "()V", j_nothing},

    {JNIIF, "mkdir", "(Ljava/lang/String;)Z", j_mkdir},
    {JNIIF, "rmdir", "(Ljava/lang/String;)Z", j_rmdir},
    {JNIIF, "printMem", "(Ljava/lang/String;)V", j_nothing},
    {JNIIF, "turnOnInputDelay", NULL, j_nothing},
    {JNIIF, "turnOffInputDelay", NULL, j_nothing},

    {ACTIVITY, "getAvailableMemory", "()J", j_mem_total},
    {ACTIVITY, "getFreeMemory", "()J", j_mem_free},
    {ACTIVITY, "isThreadComplete", "()Z", j_threads_complete},
    {ACTIVITY, "isFirstRun", "()Z", j_first_run},
    {ACTIVITY, "hasConnectivity", "()Z", j_true},           // the built-in server is always there
    {ACTIVITY, "isAirplaneMode", "()Z", j_false},
    {ACTIVITY, "wasResumedViaLocalNotification", "()Z", j_false},
    {ACTIVITY, "wasCreatedViaLocalNotification", "()Z", j_false},
    {ACTIVITY, "copyAssetsCore", "()V", j_nothing},         // on Android only a System.gc()
    {ACTIVITY, "copyAssetsAudio", "()V", j_nothing},

    // No Android notifications, and no Google shop: nothing to buy, restore or send
    {"com/ea/simpsons/LocalNotificationsCenter", "showNotification", NULL, j_nothing},
    {"com/ea/simpsons/LocalNotificationsCenter", "cancelNotification", NULL, j_nothing},
    {"com/ea/simpsons/mtx/InAppBillingWrapper", "retrieveSkuInformation", NULL, j_false},
    {"com/ea/simpsons/mtx/InAppBillingWrapper", "processUnsentJavaReceipts", NULL, j_nothing},
    {"com/ea/simpsons/mtx/InAppBillingWrapper", "restorePurchases", NULL, j_nothing},

    {"com/ea/simpsons/AppCenterJava", "Log", "(Ljava/lang/String;)V", j_game_log},
    {"com/ea/simpsons/AppCenterJava", NULL, NULL, j_nothing},   // crash-report service: nothing to do
    {"com/ea/simpsons/NetworkStatus", "getConnectionType", "()Ljava/lang/String;", j_wifi},
    {"com/ea/simpsons/NetworkStatus", "UsingMobileData", "()Z", j_false},

    {"java/lang/Class", "getClassLoader", NULL, j_get_class_loader},
    {"java/lang/ClassLoader", "loadClass", NULL, j_load_class},
    {"java/lang/Class", "forName", NULL, j_load_class},

    {NULL, "getFreeDiskSpace", NULL, j_disk_space},
    {NULL, "shareImage", "(Ljava/lang/String;)V", j_share_image},
    {NULL, "TakeScreenShot", "(Ljava/lang/String;)V", j_screenshot},
    {ACTIVITY, "getExternalDiskSpaceForSharing", "()J", j_disk_space},   // for a picture of the town

    {"java/lang/String", "getBytes", NULL, s_get_bytes},
    {"java/lang/String", "toString", NULL, s_to_string},
    {"java/lang/String", "length", "()I", s_length},
    {"java/lang/String", "<init>", "([B)V", s_new_from_bytes},
    {"java/lang/String", "<init>", "([BLjava/lang/String;)V", s_new_from_bytes},
    {NULL, "<init>", NULL, j_nothing},                      // constructors of our plain objects
    {NULL, NULL, NULL, NULL}
};

// Answers for one class come first, then the Nimble file's (java_nimble.c, which also answers some methods
// of any class: the player id map, enum constants, Nimble's callbacks), then this table's answers for any
// class (constructors of plain objects, the free disk space).
JavaFn java_find_method(const char *cls, const char *name, const char *sig) {
    for (const JavaMethodDef *d = g_methods; d->name || d->cls; d++) {
        if (!d->cls || strcmp(d->cls, cls)) continue;
        if (d->name && strcmp(d->name, name)) continue;
        if (d->sig && strcmp(d->sig, sig)) continue;
        return d->fn;
    }
    JavaFn fn = java_find_method_more(cls, name, sig);
    if (fn) return fn;
    for (const JavaMethodDef *d = g_methods; d->name || d->cls; d++) {
        if (d->cls) continue;
        if (d->name && strcmp(d->name, name)) continue;
        if (d->sig && sig && strcmp(d->sig, sig)) continue;
        return d->fn;
    }
    return NULL;
}

// Fields nobody set: answered here by class and name.
bool java_field_default(jobject obj, struct JField *f, jvalue *out) {
    (void)obj;
    return java_field_default_more(f->cls->name, f->name, f->sig, out);
}

void java_init(void) { prefs_load(); }
