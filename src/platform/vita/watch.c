// See watch.h.
#include "watch.h"
#include "menu.h"
#include "screen.h"
#include "../platform.h"
#include "../../android/bionic.h"
#include "../../android/readfile.h"
#include "../../content/album.h"
#include "../../content/packages.h"
#include "../../core/hand.h"
#include "../../core/log.h"
#include "../../core/pause.h"
#include "../../core/settings.h"
#include "../../game/pace.h"
#include "../../game/still.h"
#include "../../game/pages.h"
#include "../../game/pictures.h"
#include "../../game/sounds.h"
#include "../../audio/sound_memory.h"
#include "../../gfx/batch.h"
#include "../../gfx/gl_vita.h"
#include "../../gfx/show.h"
#include "../../server/town.h"
#include "../../ui/overlay.h"
#include <malloc.h>
#include <pthread.h>
#include <psp2/power.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include <vitaGL.h>

enum {
    LONG_MS = 1500,                              // a frame that takes longer is a long one
    PAUSE_MS = 400,                              // in the town: from here on the log says where the game is
    QUIET_MS = 2000,                             // this long without a long frame: the work is done
    TELL_MS = 10000,                             // a long frame gets a line in the log this often
    CLOSE_MS = 45000,                            // closing may take this long; then the app is ended all the same
};

static volatile uint64_t g_frame_at;             // when the current frame began
static volatile bool g_paused;
static volatile uint64_t g_closely_until;
void watch_closely(void) { g_closely_until = plat_ms() + 60000; }
static bool g_show_fps;

// How the frames went, counted by the main loop and taken over by the watching thread now and then. A frame is late when
// it took longer than two pictures of the screen.
typedef struct { uint32_t frames, late, longest_us, game_us; } Frames;
static Frames g_run;                             // game_us: the part spent in the game's own code
static uint32_t g_all_frames;
static volatile uint32_t g_slowest_us;
#define ADD(what, n) __atomic_add_fetch(&g_run.what, (uint32_t)(n), __ATOMIC_RELAXED)
extern int _newlib_heap_size_user;
// How far the heap has grown (asking malloc how much is in use makes everyone wait for the answer)
static unsigned heap_mb(void) {
    static char *base;
    char *top = sbrk(0);
    if (!base) {
        void *b = NULL;
        SceUID block = sceKernelFindMemBlockByAddr(top - 1, 0);
        if (block < 0 || sceKernelGetMemBlockBase(block, &b) < 0) return 0;
        base = b;
    }
    return (unsigned)(top - base) >> 20;
}
static const char *volatile g_closing;

// The line over every frame the game shows ("" none). Written here, read on vitaGL's display thread: always the one
// of the two that is not being shown is written, so no lock is needed there.
static char g_notes[2][96];
static int g_shown;
static char g_corner[2][28];                     // the frame counter, in the same way
static int g_corner_shown;

void watch_frame(void) {
    static uint64_t before;
    uint64_t now = plat_us();
    if (before) {
        uint32_t took = (uint32_t)(now - before);
        ADD(frames, 1);
        __atomic_add_fetch(&g_all_frames, 1, __ATOMIC_RELAXED);
        if (took > 35000) ADD(late, 1);
        if (took > g_run.longest_us) g_run.longest_us = took;
        if (took > g_slowest_us) g_slowest_us = took;
    }
    before = g_paused ? 0 : now;
    g_frame_at = now / 1000;
}
void watch_drawn(void) { ADD(game_us, plat_us() - g_frame_at * 1000); }
void watch_pause(bool on) {
    g_paused = on;
    g_show_fps = settings_number("show-fps", 0) != 0;
    watch_frame();
}
void watch_closing(const char *text) { g_closing = text; }
bool watch_is_closing(void) { return g_closing != NULL; }
uint32_t watch_slowest(void) {
    uint32_t was = __atomic_exchange_n(&g_slowest_us, 0, __ATOMIC_RELAXED) / 1000;
    uint64_t now = plat_ms(), at = g_frame_at, busy = now > at ? now - at : 0;
    return busy > was ? (uint32_t)busy : was;
}

static void set_note(const char *text) {
    int next = !g_shown;
    snprintf(g_notes[next], sizeof g_notes[0], "%s", text);
    __atomic_store_n(&g_shown, next, __ATOMIC_RELEASE);
}

static int g_w = 960, g_h = 544, g_pitch = 960;  // of the game's pictures

static volatile bool g_game_shows;               // the game has shown a frame

// vitaGL is about to show a frame (called on its display thread)
static void on_display(void *framebuffer) {
    const char *text = g_notes[__atomic_load_n(&g_shown, __ATOMIC_ACQUIRE)];
    const Picture p = { framebuffer, g_pitch, g_w, g_h };
    g_game_shows = true;
    menu_sees(&p);
    if (!menu_hides_game()) overlay_draw(framebuffer, g_pitch, g_w, g_h);
    if (text[0]) screen_note(&p, text);
    text = g_corner[__atomic_load_n(&g_corner_shown, __ATOMIC_ACQUIRE)];
    if (g_show_fps && text[0]) screen_corner(&p, text);
}

// Over the picture that is on the screen now: during a long frame no other one comes. Only when the text or the
// picture is another one than last time, or it would flicker.
static void write_over(const char *text) {
    if (!g_game_shows) return;                   // what is on the screen is the text screen's, and its memory isn't ours any more
    static char last[96];
    static void *last_base;
    static uint64_t last_frame;
    SceDisplayFrameBuf fb;
    memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb;
    if ((sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_IMMEDIATE) < 0 || !fb.base) &&
        (sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 || !fb.base)) return;
    if (fb.pixelformat != SCE_DISPLAY_PIXELFORMAT_A8B8G8R8) return;
    if (fb.base == last_base && g_frame_at == last_frame && !strcmp(text, last)) return;
    const Picture p = { fb.base, (int)fb.pitch, (int)fb.width, (int)fb.height };
    screen_note(&p, text);
    last_base = fb.base;
    last_frame = g_frame_at;
    snprintf(last, sizeof last, "%s", text);
}

bool watch_combo_held(void) {
    SceCtrlData pad;
    memset(&pad, 0, sizeof pad);
    sceCtrlPeekBufferPositive(0, &pad, 1);
    return (pad.buttons & SCE_CTRL_START) && (pad.buttons & SCE_CTRL_SELECT);
}

static void tell(uint64_t busy) {
    char last[160];
    unsigned opened = bionic_file_opens(last, sizeof last);
    CardTime c = rf_card_time();
    LOGI("busy", "one frame has taken %u s so far; %u files opened since the start, the last: %s; heap %u MB; the card so far: "
         "%u look-ups %u ms, %u reads %u ms (%u MB), %u MB were ready, %u MB read ahead", (unsigned)(busy / 1000), opened, last, heap_mb(),
         c.opens, c.open_ms, c.reads, c.read_ms, c.read_kb >> 10, c.ready_kb >> 10, c.ahead_kb >> 10);
}

static void report(unsigned ms) {
    Frames f;
    f.frames = __atomic_exchange_n(&g_run.frames, 0, __ATOMIC_RELAXED);
    f.late = __atomic_exchange_n(&g_run.late, 0, __ATOMIC_RELAXED);
    f.longest_us = __atomic_exchange_n(&g_run.longest_us, 0, __ATOMIC_RELAXED);
    f.game_us = __atomic_exchange_n(&g_run.game_us, 0, __ATOMIC_RELAXED);
    CardTime c = rf_card_time();
    PictureCount p = gl_pictures();
    LOGI("vita", "battery %d%%%s; %.1f fps; the game's part of a frame %.1f ms; %u late frames, the longest %u ms; heap %u MB of %u; free for textures: "
         "video %u MB, main %u MB, the rest %u MB; for the game beside its heap: %u MB, and %u MB of it are in slow memory; its %u pictures take %u MB (%u at most); the card so far: %u look-ups %u ms, %u reads %u ms (%u MB)", scePowerGetBatteryLifePercent(), scePowerIsBatteryCharging() ? ", charging" : "", (double)f.frames * 1000 / ms,
         f.frames ? (double)f.game_us / 1000 / f.frames : 0.0, f.late, f.longest_us / 1000, heap_mb(), (unsigned)_newlib_heap_size_user >> 20,
         (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 20), (unsigned)(vglMemFree(VGL_MEM_RAM) >> 20), (unsigned)(vglMemFree(VGL_MEM_PHYCONT) >> 20),
         (unsigned)(gl_fast_left() >> 20), (unsigned)(gl_slow_used() >> 20), p.count, p.bytes >> 20, p.most >> 20, c.opens, c.open_ms, c.reads, c.read_ms, c.read_kb >> 10);
    const ShowCount map = show_count();
    if (map.frames || map.direct) LOGI("show", "%u pictures of the map for %u frames of the game (%.1f and %.1f a second); %u frames were drawn as usual%s%s; %u pictures late, the longest %u ms; the game waited %u ms", map.shown, map.frames,
                                   ms ? map.shown * 1000.0 / ms : 0.0, ms ? map.frames * 1000.0 / ms : 0.0, map.direct, map.why ? ", the last one: " : "", map.why ? map.why : "", map.late, map.longest_ms, map.waited_ms);
    const PaceCount t = pace_count();
    const BatchCount d = batch_count();
    const StillCount again = still_count();
    const PicturesRead r = pictures_count();
    const unsigned frames = d.frames ? d.frames : 1;
    LOGI("town", "its turn: in every %u. frame now, %u times, %.1f ms each, drawing %.1f ms, and %.1f ms when it is shown again as it was (%u times; not %u times as the map had moved too far, %u as something had changed, %u as it was not kept%s%s), each picture for %u of the screen's; a frame: %u drawings, %u of them outside, %u calls for the graphics, %u corners (no room for %u; not whole %u; copies %u KB); pictures: the thread read %u in %u ms, the game %u; not there yet when they were to be drawn: %u in %u frames, a small one instead %u times",
         t.every, t.turns, t.turns ? (double)t.ms / t.turns : 0.0, (double)t.draws, (double)t.again, again.used, again.moved, again.changed, again.not_kept, again.not_kept ? ": " : "", again.not_kept ? again.why : "", t.screens, d.drawings / frames, d.left_out / frames, (d.calls + d.drawings - d.joined - d.left_out) / frames, d.corners / frames, d.too_many, d.broken, d.copied_kb, r.read, r.ms, r.at_once, r.missing, r.frames, r.small);
    const HandCount hand = hand_count();
    LOGI("hand", "the other hand did %u things in %u ms; the frame had to wait for it %u ms in all", hand.done, hand.busy_ms, hand.waited_ms);
    char tight[160];
    pages_tell(tight, sizeof tight);
    if (*tight) LOGI("pages", "wanted: %s", tight);
    const AlbumCount a = album_count();
    LOGI("album", "%d pictures in %d pages, %d of them in memory (room for %d); read %u pages in %u ms, and unpacked %u pictures", a.pictures, a.pages, a.in_memory, a.room, a.fetched, a.ms, a.read);
    const HeapPages h = heap_pages();
    const uint64_t asked = plat_us();
    const struct mallinfo m = mallinfo();
    LOGI("heap", "%u KB in use, %u KB free in it; the small blocks: %u KB in use in %u KB of pages, %u KB of them empty (counted in %u us)", (unsigned)m.uordblks >> 10, (unsigned)m.fordblks >> 10,
         h.in_use_kb, h.pages_kb, h.empty_kb, (unsigned)(plat_us() - asked));
    const SoundCount n = sounds_count();
    LOGI("sound", "%u sounds there (%u KB) for %u players; read by the thread: %u in %u ms, at once: %u; opened from memory: %u, waited: %u times, too many: %u times", n.there, n.kb, n.players, n.read, n.ms, n.at_once, n.shared, n.waited, n.too_many);
    const SoundMemory s = sound_memory();
    LOGI("sound", "its memory: %u KB, %u KB at most; %u KB from elsewhere, %u times none", (unsigned)(s.used >> 10), (unsigned)(s.most >> 10), (unsigned)(s.elsewhere >> 10), s.refused);
}

static void show_fps(uint64_t now) {
    static uint64_t since;
    static uint32_t before;
    if (now - since < 1000) return;
    uint32_t n = __atomic_load_n(&g_all_frames, __ATOMIC_RELAXED);
    int next = !g_corner_shown;
    static unsigned maps;
    const unsigned map = show_pictures(), town = since ? (unsigned)((n - before) * 1000 / (now - since)) : 0;
    if (show_is_on()) snprintf(g_corner[next], sizeof g_corner[0], "%u map, %u town", since ? (unsigned)((map - maps) * 1000 / (now - since)) : 0, town);
    else snprintf(g_corner[next], sizeof g_corner[0], "%u fps", town);
    maps = map;
    __atomic_store_n(&g_corner_shown, next, __ATOMIC_RELEASE);
    since = now;
    before = n;
}

// Ends the app here and now. Not log_close(): the next start then keeps this log (log.c).
static void end_now(const char *why) {
    LOGW("vita", "%s", why);
    log_flush();
    sceKernelExitProcess(0);
}

static void *watch_thread(void *u) {
    (void)u;
    sceKernelChangeThreadPriority(sceKernelGetThreadId(), 100);      // before the game's threads (160)
    uint64_t work_since = 0, last_long = 0, combo_since = 0, closing_since = 0, told = 0, awake = 0, reported = plat_ms();
    for (;;) {
        sceKernelDelayThread(100 * 1000);
        uint64_t now = plat_ms(), frame_at = g_frame_at, busy = now > frame_at ? now - frame_at : 0;
        if (g_closing) {
            set_note(g_closing);
            write_over(g_closing);
            if (!closing_since) closing_since = now;
            if (now - closing_since > CLOSE_MS) end_now("closing took too long: ended without waiting for the game");
            continue;
        }

        if (g_paused) { work_since = 0; reported = now; continue; }
        show_fps(now);
        if (now - reported >= (now < g_closely_until ? 5000 : 30000)) { report((unsigned)(now - reported)); reported = now; }
        bool menu = menu_hides_game();           // it has the screen, and says itself how far the loading is

        // Is the game at work? A row of long frames with short ones between them counts as one piece of work
        bool long_frame = busy > LONG_MS;
        if (long_frame) { last_long = now; if (!work_since) work_since = frame_at; }
        else if (work_since && now - last_long > QUIET_MS) work_since = 0;

        char text[96] = "";
        int done, total;
        bool reading = packages_loading(&done, &total);
        if (town_not_saved()) snprintf(text, sizeof text, "Your town can't be saved: is the memory card full?");
        else if (work_since) snprintf(text, sizeof text, "One moment... %u s", (unsigned)((now - work_since) / 1000));
        else if (reading) snprintf(text, sizeof text, "Reading the game's content: %d of %d", done, total);
        set_note(menu ? "" : text);
        if (long_frame && !menu) write_over(text);
        if ((text[0] || menu) && now - awake > 5000) { awake = now; sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT); }
        if (busy > PAUSE_MS && !menu) pause_tell((unsigned)busy);
        if (busy > 5000 && now - told > TELL_MS) { told = now; tell(busy); }

        // Between frames the main loop looks at START + SELECT itself (and saves the town); inside one it can't
        if (!long_frame || !watch_combo_held()) combo_since = 0;
        else if (!combo_since) combo_since = now;
        else if (now - combo_since > 1000) {
            if (!menu) write_over("Closing...");
            end_now("closing (START + SELECT) in the middle of a long frame");
        }
    }
    return NULL;
}

void watch_start(int width, int height) {
    g_w = width;
    g_h = height;
    g_pitch = (width + 63) & ~63;                // (vitaGL's DISPLAY_STRIDE)
    g_show_fps = settings_number("show-fps", 0) != 0;
    pthread_t t;
    pthread_attr_t a;
    watch_frame();
    vglSetDisplayCallback(on_display);
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, 64 * 1024);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    if (pthread_create(&t, &a, watch_thread, NULL) != 0) LOGW("vita", "the watching thread could not be started");
    pthread_attr_destroy(&a);
}
