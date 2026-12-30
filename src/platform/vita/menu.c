// See menu.h.
#include "menu.h"
#include "watch.h"
#include "../platform.h"
#include "../../android/bionic.h"
#include "../../core/log.h"
#include "../../core/settings.h"
#include "../../game/events.h"
#include "../../game/game.h"
#include "../../gfx/gl_vita.h"
#include "../../server/towns.h"
#include "../../ui/chooser.h"
#include "../../ui/fixmenu.h"
#include "../../ui/pause.h"
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/cpu.h>
#include <psp2/kernel/dmac.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <vitaGL.h>

// ---- the screen: two pictures in video memory, shown in turn --------------------------------------------------------
#ifndef QUICK_MS
#define QUICK_MS 250                              // a frame below this is a quick one: the game has nothing big to do any more
#endif
#ifndef UI_FOLDER                                  // (the bench has it elsewhere)
#define UI_FOLDER "app0:ui/"
#endif
enum { PICTURE = UI_W * UI_H * 4, LAYER = UI_W * UI_LAYER_H * 4 };
static uint32_t *g_shown[2], *g_draw, *g_back;   // g_draw: where it is drawn, in fast memory; g_back: what is behind it

bool menu_prepare(void) {
    player_files(UI_FOLDER);
    if (!draw_load(UI_FOLDER "ui.bin")) { LOGE("menu", "ui/ui.bin is missing in the app or damaged"); return false; }
    for (int i = 0; i < 2; i++) {
        SceUID b = sceKernelAllocMemBlock("tsto_menu", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, 2 << 20, NULL);
        if (b < 0 || sceKernelGetMemBlockBase(b, (void **)&g_shown[i]) < 0) { LOGE("menu", "no video memory for the menus (%#x)", (unsigned)b); return false; }
    }
    return true;
}
static void end(void) { player_look(-1); heap_give(g_draw); heap_give(g_back); g_draw = g_back = NULL; }
// The menu's pictures are read for every point that is mixed. So they go where the processor reads fast, in the C library's heap, when that has plenty; else
// wherever there is room, which may be memory that is read many times slower
static uint32_t *take_picture(size_t n) {
    void *p = heap_take_spare(n);
    return p ? p : heap_take(n);
}
static bool begin(void) {
    g_draw = take_picture(LAYER);                // (as high as a layer: while the menu slides it holds one)
    g_back = take_picture(PICTURE);
    if (!player_look(settings_number("menu-look", 0))) LOGW("menu", "that look can't be read: the usual one is shown");
    if (g_draw && g_back) return true;
    LOGE("menu", "no memory for the menu");
    end();
    return false;
}

static int g_at;
static void to_screen(void) {                    // g_shown[g_at] is ready
    const SceDisplayFrameBuf fb = { sizeof fb, g_shown[g_at], UI_W, SCE_DISPLAY_PIXELFORMAT_A8B8G8R8, UI_W, UI_H };
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
}
static void show(const UiView *v, int lower) {
    player_draw(g_draw, g_back, v, lower);
    g_at = !g_at;
    memcpy(g_shown[g_at], g_draw, PICTURE);
    to_screen();
}
// It pops up from below, a little too far, and swings into its place; it goes down in one go
// Up to 0.5.0 every step of it drew the whole player anew. Now it is drawn once, into a layer (in g_draw), and that is only laid over g_back
static void slide(const UiView *v, bool in) {
    enum { UP = 12, SWING = 10, DOWN = 12, TOO_FAR = 26 };
    static const int8_t swing[SWING] = { 24, 18, 9, 0, -6, -8, -6, -3, -1, 0 };           // how much too high
    uint32_t *spare = take_picture(LAYER), *layer = spare ? g_draw : NULL;                // (no memory: as before)
    if (layer) { player_layer(layer, spare, v); heap_give(spare); }
    for (int i = 0, all = in ? UP + SWING : DOWN; i < all; i++) {
        const int lower = !in ? UI_H * (i + 1) * (i + 1) / (DOWN * DOWN) : i < UP ? (UI_H + TOO_FAR) * (UP - 1 - i) * (UP - 1 - i) / (UP * UP) - TOO_FAR : -swing[i - UP];
        if (!layer) { show(v, lower); continue; }
        g_at = !g_at;
        player_slide(g_shown[g_at], g_back, layer, lower);
        to_screen();
    }
}

// While the game loads, the player can be put away, to see the game's own picture
static volatile bool g_open, g_leads, g_hidden;
bool menu_is_open(void) { return g_open; }
enum { MENU_AWAKE_MS = 3 * 60 * 1000 };
bool menu_hides_game(void) { return g_open && !g_hidden; }
bool menu_leads(void) { return g_leads; }

// ---- the buttons and the touch screen ----------------------------------------------------------------------------------
// What has been pressed since the last call; up and down come again while they are held. *where: what was touched
// The Vita keeps what the last moments were, 60 a second. Drawing a menu takes longer than one, and a quick press or tap may be over when it is done: so everything
// since the last look counts
enum { MOMENTS = 32 };
static unsigned held_since(SceCtrlData *pad) {   // all buttons that were down since then; pad: as it is now
    static SceCtrlData seen[MOMENTS];
    static uint64_t last;
    const int n = sceCtrlPeekBufferPositive(0, seen, MOMENTS);
    sceCtrlPeekBufferPositive(0, pad, 1);
    unsigned down = pad->buttons;
    for (int i = 0; i < n; i++) if (last && seen[i].timeStamp > last) down |= seen[i].buttons;
    last = pad->timeStamp;
    return down;
}
static bool finger_came(int *x, int *y) {        // a finger came down since then: where. Else where it is now (-1: nowhere), and false. x NULL: from now on
    static SceTouchData seen[MOMENTS];
    static uint64_t last;
    static bool down;
    const int n = sceTouchPeek(SCE_TOUCH_PORT_FRONT, seen, MOMENTS);
    if (!x) {
        down = true;                             // (one that is there when a menu opens doesn't count)
        for (int i = 0; i < n; i++) if (seen[i].timeStamp > last) last = seen[i].timeStamp;
        return false;
    }
    *x = *y = -1;
    for (;;) {                                   // the oldest first
        const SceTouchData *next = NULL;
        for (int i = 0; i < n; i++) if (seen[i].timeStamp > last && (!next || seen[i].timeStamp < next->timeStamp)) next = &seen[i];
        if (!next) return false;
        last = next->timeStamp;
        const bool now = next->reportNum > 0, came = now && !down;
        down = now;
        *x = now ? next->report[0].x / 2 : -1;
        *y = now ? next->report[0].y / 2 : -1;
        if (came) return true;                   // (what comes after it: next time)
    }
}

static unsigned pressed(const UiView *v, int *where) {
    static const struct { unsigned button, in; } buttons[] = {
        { SCE_CTRL_UP, UI_IN_UP }, { SCE_CTRL_DOWN, UI_IN_DOWN }, { SCE_CTRL_CROSS, UI_IN_YES }, { SCE_CTRL_CIRCLE, UI_IN_BACK }, { SCE_CTRL_SQUARE, UI_IN_NEW },
        { SCE_CTRL_TRIANGLE, UI_IN_COPY }, { SCE_CTRL_SELECT, UI_IN_DELETE }, { SCE_CTRL_LEFT, UI_IN_LEFT }, { SCE_CTRL_RIGHT, UI_IN_RIGHT }, { SCE_CTRL_START, UI_IN_START } };
    static unsigned last = ~0u;                  // (what is held when a menu opens doesn't count)
    static uint64_t again;
    SceCtrlData pad;
    const unsigned held = held_since(&pad);
    if (!v) { last = ~0u; finger_came(NULL, NULL); return 0; }
    unsigned now = 0;
    for (size_t i = 0; i < sizeof buttons / sizeof *buttons; i++) if (held & buttons[i].button) now |= buttons[i].in;
    float x = (float)(pad.lx - 128) / 127, y = (float)(pad.ly - 128) / 127, other_x = (float)(pad.rx - 128) / 127, other_y = (float)(pad.ry - 128) / 127;
    sticks_read(&x, &y, &other_x, &other_y);     // (the stick that moves the map does it here as well; switched off it counts for nothing)
    if (y < -0.55f) now |= UI_IN_UP;
    if (y > 0.55f) now |= UI_IN_DOWN;
    if (player_sideways(v)) {                    // (covers: left and right are its up and down)
        if (now & UI_IN_LEFT || x < -0.55f) now = (now & ~UI_IN_LEFT) | UI_IN_UP;
        if (now & UI_IN_RIGHT || x > 0.55f) now = (now & ~UI_IN_RIGHT) | UI_IN_DOWN;
    }
    unsigned fresh = now & ~last;
    uint64_t t = plat_ms();
    if (now != last) again = t + 400;
    else if (t >= again) { fresh |= now & (UI_IN_UP | UI_IN_DOWN | UI_IN_LEFT | UI_IN_RIGHT); again = t + 110; }
    last = now;
    *where = UI_NOTHING;
    int fx = -1, fy = -1;
    const bool came = finger_came(&fx, &fy);
    if (fx >= 0) {
        const int there = g_hidden ? UI_OK : player_touched(v, fx, fy);
        if (came || there <= UI_SLIDER) *where = there;                      // (a slider goes along with the finger)
    }
    return fresh;
}
static void forget_pressed(void) { pressed(NULL, NULL); }

static const char *corner(void) {                // the time and the battery
    static char text[24];
    time_t t = (time_t)(plat_realtime_us() / 1000000 + plat_utc_offset_s());
    struct tm tm = {0};
    gmtime_r(&t, &tm);
    int battery = scePowerGetBatteryLifePercent();
    if (battery >= 0) snprintf(text, sizeof text, "%02d:%02d   %d%%", tm.tm_hour, tm.tm_min, battery);
    else snprintf(text, sizeof text, "%02d:%02d", tm.tm_hour, tm.tm_min);
    return text;
}

// ---- the game's picture, for behind the player --------------------------------------------------------------------------
static volatile enum { NOT_NEEDED, WANTED, HERE } g_picture;
static uint32_t *g_seen;
static int g_seen_w, g_seen_h;

// Is there something on it yet? The game's first pictures are empty
static bool has_colours(const Picture *p) {
    uint32_t seen[12];
    int n = 0;
    for (int i = 0; i < 24; i++) {
        uint32_t c = p->pixels[(p->h * (1 + i % 4) / 5) * p->pitch + p->w * (1 + i / 4) / 7] & 0xf0f0f0;
        int k = 0;
        while (k < n && seen[k] != c) k++;
        if (k == n && n < 12) seen[n++] = c;
    }
    return n >= 8;
}
void menu_sees(const Picture *p) {
    static int good;
    if (g_picture != WANTED) return;
    if (!has_colours(p)) { good = 0; return; }
    if (++good < 12) return;                     // it may fade in
    good = 0;
    for (int y = 0; y < p->h; y++) memcpy(g_seen + y * p->w, p->pixels + y * p->pitch, (size_t)p->w * 4);
    g_seen_w = p->w;
    g_seen_h = p->h;
    __atomic_store_n(&g_picture, HERE, __ATOMIC_RELEASE);
}

// ---- which town, while the game loads --------------------------------------------------------------------------------------
static void plain_back(void) {                   // (no picture came)
    for (int y = 0; y < UI_H; y++) for (int x = 0; x < UI_W; x++) g_back[y * UI_W + x] = 0xff000000u | (uint32_t)(120 - y / 8) << 16 | (uint32_t)(70 + y / 6) << 8 | (uint32_t)(60 + y / 5);
}

// Triangle, or its key on the screen, puts the player away; Triangle, or a finger anywhere, brings it back
static void hide(const UiView *v, bool away) {
    LOGI("menu", away ? "the player is put away" : "the player is back");
    if (away) slide(v, false);
    vglSetDisplayHold(away ? GL_FALSE : GL_TRUE);
    g_hidden = away;
    if (!away) slide(v, true);
    forget_pressed();
}

// After the choice: until the town is there, or until the game has something to say (it draws quick frames and doesn't get on)
static void wait_for_town(void) {
    uint64_t quick_since = 0;
    forget_pressed();
    while (!watch_is_closing()) {
        uint64_t now = plat_ms();
        const UiView *v = loading_view(now, towns_chosen());
        if (!g_hidden) show(v, 0);
        for (int i = 0; i < 8; i++) {
            int where;
            const unsigned in = pressed(v, &where);
            if ((in & UI_IN_COPY) || where == UI_KEY - 1 || (g_hidden && where != UI_NOTHING)) { hide(v, !g_hidden); break; }
            plat_sleep_ms(17);
        }
        uint32_t slowest = watch_slowest();      // (of the frames since the last call; one that isn't over counts as well)
        if (slowest > QUICK_MS) quick_since = 0;
        else if (!quick_since) quick_since = now;
        if (game_stage() == GAME_IN_TOWN && quick_since && now - quick_since > 500) { loading_done(now); break; }
        if (quick_since && now - quick_since > (towns_served() ? 6000 : 40000)) { LOGW("menu", "the game doesn't get on: its own picture is shown"); break; }
    }
    if (!watch_is_closing() && !g_hidden) slide(loading_view(plat_ms(), towns_chosen()), false);
}

// The button that is pressed next, whichever it is ("Controls": for its new choice)
static PadButton next_button(void) {
    static const struct { unsigned vita; PadButton ours; } buttons[] = {
        { SCE_CTRL_CROSS, PAD_CROSS }, { SCE_CTRL_CIRCLE, PAD_CIRCLE }, { SCE_CTRL_SQUARE, PAD_SQUARE }, { SCE_CTRL_TRIANGLE, PAD_TRIANGLE },
        { SCE_CTRL_LTRIGGER, PAD_L }, { SCE_CTRL_RTRIGGER, PAD_R }, { SCE_CTRL_SELECT, PAD_SELECT }, { SCE_CTRL_START, PAD_START } };
    SceCtrlData pad;
    SceTouchData td;
    unsigned last = ~0u;                         // (what is held already doesn't count)
    for (;;) {
        sceCtrlPeekBufferPositive(0, &pad, 1);
        for (size_t i = 0; i < sizeof buttons / sizeof *buttons; i++) if (pad.buttons & ~last & buttons[i].vita) return buttons[i].ours;
        last = pad.buttons;
        if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) > 0 && td.reportNum) return PAD_START;       // a finger: it stays as it was
        plat_sleep_ms(16);
    }
}

// "Options" among the towns: the START menu, as far as it makes sense before a town is open
static bool g_options;
static const UiView *towns_view(void) { return g_options ? pause_view(corner()) : chooser_view(corner()); }
static bool towns_press(unsigned in, int where) {                            // true: a town has been chosen
    if (!g_options) {
        const bool chosen = chooser_press(in, where);
        if (chooser_wants_options()) { g_options = true; pause_open_before(); }
        return chosen;
    }
    if (pause_press(in, where) != PAUSE_STAYS) { g_options = false; }
    if (pause_wants_button()) { show(pause_view(corner()), 0); pause_button(next_button()); forget_pressed(); }
    return false;
}

static int towns_thread(SceSize n, void *u) {
    (void)n; (void)u;
    bool asked = settings_number("ask-town", 0) != 0;                        // "Another town" in the START menu brought us here
    if (asked) settings_set_number("ask-town", 0);
    chooser_open();
    loading_start(plat_ms());
    for (int i = 0; g_picture != HERE && i < 1500; i++) plat_sleep_ms(20);
    if (g_picture == HERE) picture_fit(g_back, g_seen, g_seen_w, g_seen_w, g_seen_h);
    else { plain_back(); LOGW("menu", "the game showed no picture in 30 s"); }
    g_picture = NOT_NEEDED;
    heap_give(g_seen);
    g_open = true;
    vglSetDisplayHold(GL_TRUE);
    forget_pressed();
    LOGI("menu", "the towns are on the screen");
    slide(towns_view(), true);
    bool waited = false;
    for (int since = 0; !watch_is_closing(); since++) {
        int where;
        unsigned in = pressed(towns_view(), &where);
        if (towns_wanted() && !waited) { waited = true; loading_asked(plat_ms()); LOGI("menu", "the game is ready for its town"); }
        if (towns_press(in, where)) break;
        if (waited && !asked && chooser_untouched()) { LOGI("menu", "nobody chose"); chooser_take(); break; }
        if (in || where != UI_NOTHING || since % 60 == 0 || player_moves()) show(towns_view(), 0); else plat_sleep_ms(16);
    }
    if (!waited) LOGI("menu", "chosen while the game still loads");
    wait_for_town();
    LOGI("menu", "the game has the screen");
    vglSetDisplayHold(GL_FALSE);
    end();
    g_open = g_leads = g_hidden = false;
    return sceKernelExitDeleteThread(0);
}

bool menu_settle(void) {
    static bool done;
    if (done || !towns_decided() || game_stage() == GAME_IN_TOWN) return true;
    done = true;
    if (pause_starts_anew()) return false;
    game_settings("a town is chosen");
    events_decide();
    pause_town_opens();
    return true;
}

void menu_towns(void) {
    if (!g_shown[1] || !begin()) return;
    g_seen = heap_take(UI_W * UI_H * 4);
    if (!g_seen) { end(); return; }
    towns_ask();
    g_leads = true;
    g_picture = WANTED;
    SceUID t = sceKernelCreateThread("tsto_towns", towns_thread, 0x10000100 - 20, 0x10000, 0, SCE_KERNEL_CPU_MASK_USER_2, NULL);
    if (t >= 0 && sceKernelStartThread(t, 0, NULL) >= 0) return;
    LOGE("menu", "no thread for the menu (%#x): the town played last is opened", (unsigned)t);
    g_picture = NOT_NEEDED;
    g_leads = false;
    towns_choose(towns_chosen());
}

// ---- the START menu: what is in it is in src/ui/pause.c ------------------------------------------------------------------
bool menu_asks(void) { return !g_open && !g_leads && g_shown[1] && fixmenu_wanted(); }
MenuAnswer menu_pause(bool asks) {
    if (g_open || g_leads) return MENU_GO_ON;    // (the menu of the loading is there or about to be, and it draws in the same pictures)
    SceDisplayFrameBuf fb;
    memset(&fb, 0, sizeof fb);
    fb.size = sizeof fb;
    sceDisplayWaitVblankStartMulti(3);           // the last frames are on their way to the screen
    if (!g_shown[1] || sceDisplayGetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME) < 0 || !fb.base || !begin()) return MENU_GO_ON;
    uint32_t *seen = take_picture((size_t)fb.pitch * fb.height * 4);
    if (seen) { memcpy(seen, fb.base, (size_t)fb.pitch * fb.height * 4); picture_fit(g_back, seen, (int)fb.pitch, (int)fb.width, (int)fb.height); heap_give(seen); }
    else plain_back();
    if (asks) pause_open_asking(); else pause_open();
    forget_pressed();
    slide(pause_view(corner()), true);
    if (asks) forget_pressed();                  // (it comes by itself: what is pressed for the game meanwhile is no answer)
    PauseAnswer answer = PAUSE_STAYS;
    uint64_t touched = plat_ms();
    for (int since = 1; answer == PAUSE_STAYS; since++) {
        const UiView *v = pause_view(corner());
        if (since % 60 == 0 || player_moves()) show(v, 0);                   // (the time)
        int where;
        const unsigned in = pressed(v, &where);
        if (in || where != UI_NOTHING) {
            answer = pause_press(in, where);
            show(pause_view(corner()), 0);
            if (pause_wants_button()) { pause_button(next_button()); forget_pressed(); show(pause_view(corner()), 0); }
        } else if (!player_moves()) plat_sleep_ms(16);
        // (the screen stays on while the menu is in use; left alone, the Vita may sleep as it does elsewhere)
        if (in || where != UI_NOTHING) touched = plat_ms();
        if (plat_ms() - touched < MENU_AWAKE_MS) sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DEFAULT);
    }
    slide(pause_view(corner()), false);
    if (asks) fixmenu_close();
    end();
    // Not the button that closed the menu goes to the game, or opens it again
    SceCtrlData pad;
    do { plat_sleep_ms(16); sceCtrlPeekBufferPositive(0, &pad, 1); } while (pad.buttons & (SCE_CTRL_START | SCE_CTRL_CROSS | SCE_CTRL_CIRCLE));
    return answer == PAUSE_RESTARTS ? MENU_RESTART : answer == PAUSE_CLOSES ? MENU_CLOSE : MENU_GO_ON;
}
