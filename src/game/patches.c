// Small fixes inside the game's library, for faults in EA's code that our setup can reach and a
// phone never did. Each one checks the instructions it replaces first: a different library build
// is left alone (and the log says so).
#include "patches.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <stdint.h>
#include <string.h>

// ---- ScorpioDLCIndex::receiveFile without a matching package (patches.S) ------------------------------
// 0.1.3 crash, libscorpio+0x476ee4 reading address 0x10: the game found a finished download in its
// DOWNLOADCACHE folder for a package it had not registered yet, and receiveFile read through the null
// entry. The server now turns that download route off (EnableBGDownloadAndroid=0, server.c); this guard
// keeps any other route from ending the same way.
#define RF_SITE 0x476ee4u
#define RF_CONTINUE 0x476eecu
#define RF_RETURN 0x47868cu
static const uint32_t g_rf_original[2] = { 0xe5d60010u /* ldrb r0, [r6, #16] */, 0xe3500000u /* cmp r0, #0 */ };

uintptr_t g_patch_rf_continue, g_patch_rf_return;   // read by the stub
extern void patch_receivefile_entry(void);

void patch_receivefile_unknown(const char *name) {
    static int times;
    if (times++ < 20)
        LOGW("patch", "content: the game received \"%s\" but has no package waiting for it (skipped)",
             name ? name : "?");
}

static bool same_code(uintptr_t at, const uint32_t *want, size_t n) {
    return !memcmp((const void *)at, want, n * sizeof *want);
}

// ---- threads whose object is deleted a moment too early -------------------------------------------------
// The game's thread class: Run() does the work, then the thread's last step (libscorpio 0x12ebf64) writes 0 into the
// object, "ended". The content update (0x475790) looks at a mark that Run() itself sets, and deletes the job as soon
// as it sees that: when the thread has not come to its last step yet, that 0 lands in freed memory and breaks the
// heap. On the bench about one start in a hundred crashed or hung from it, always when the content index had
// been read; a freeze or crash on the Vita that comes and goes can have the same cause.
// So the class's destructor (0x12ebf7c, all its uses go through it) now waits for that last step first.
#define THREAD_DTOR 0x12ebf7cu
static const uint32_t g_thread_dtor[9] = {
    0xe59f101cu /* ldr r1, [pc, #28] (the class's vtable) */, 0xe5902004u /* ldr r2, [r0, #4] */, 0xe08f1001u, 0xe2811008u,
    0xe3520000u, 0xe5801000u /* str r1, [r0] */, 0x13a01001u, 0x15801004u /* strne r1, [r0, #4] */, 0xe12fff1eu };

typedef struct {
    uintptr_t vtable;
    volatile int state;                          // 0 ended (or never started), 1 asked to stop, 3 running
    uint32_t thread;                             // its pthread_t
} GameThread;
static uintptr_t g_thread_vtable;

static void *thread_destroy(GameThread *t) {     // (a destructor returns its object: ARM's C++ rules)
    bool itself = t->thread == bionic_thread_self();
    int ms = 0;
    for (; t->state && !itself && ms < 500; ms++) plat_sleep_ms(1);
    if (ms) LOGI("patch", "a thread's object is deleted: waited %d ms for the thread to end%s", ms, t->state ? " (it did not)" : "");
    t->vtable = g_thread_vtable;                 // from here: what the original does
    if (t->state) t->state = 1;
    return t;
}

// ---- a loading step that fails on the way home ------------------------------------------------------------
// TNTConnectionTaskList is the row of steps (log in, save, load the town) of a loading screen. When one of them fails, its
// handler (libscorpio 0x4d7988) first asks whether it was the login, through a pointer that is only set when there is a login
// in the row. Coming home from another town there is none: the game crashed (fault address 0xc) instead of telling the user.
// Without a login the failure now goes straight to what every row of steps does with one.
#define STEP_FAILED 0x4d7988u
#define ROW_STEP_FAILED 0x1332938u
static const uint32_t g_step_failed[6] = { 0xe92d4c70u, 0xe28db010u, 0xe24dd018u, 0xe1a04000u, 0xe5900074u /* ldr r0, [r0, #116] */, 0xe1a05001u };
static void (*g_step_failed_game)(uint32_t *row, int step), (*g_row_step_failed)(uint32_t *row, int step);

static void step_failed(uint32_t *row, int step) {
    static int told;                             // (the game tries again at once, ten times a second)
    if (told++ < 20) LOGW("patch", "a loading step failed: number %d%s", step, row[29] ? "" : " (with no login in the row)");
    (row[29] ? g_step_failed_game : g_row_step_failed)(row, step);
}

// ---- a moving picture whose file isn't there --------------------------------------------------------------------
// The buttons of events get two small animations from a content package. Without that package the game crashed when it set them to their
// first picture (0x13493b4, fault address 0x24). Now such a button just comes without them.
#define ANIMATION_SET 0x13493b4u
static const uint32_t g_animation_code[5] = { 0xe92d4c70u, 0xe28db010u, 0xe1a04000u, 0xe5900024u /* ldr r0, [r0, #36]: what the file held */, 0xe5942030u };
static int (*g_animation_set)(void *animation, int which);

static int animation_set(void *animation, int which) {
    static int told;
    if (animation && ((void **)animation)[9]) return g_animation_set(animation, which);
    if (told++ < 20) LOGW("patch", "content: an animation's file is missing (left out)");
    return 0;
}

// ---- the game's own log --------------------------------------------------------------------------------
// The game logs its state changes ("SetNextState <X> from <Y>"), its network handlers and its errors only
// when the word at libscorpio+0x1a44ee0 is set (a debug build sets it; the 46 places that read it only test
// it). The lines then go to Java's AppCenterJava.Log(String), which java_side.c writes to our log as [game].
// Checked first: the two instructions at 0x44d86c that load that word in BGStateMachine::SetNextState.
#define GAMELOG_FLAG 0x1a44ee0u
#define GAMELOG_SITE 0x44d86cu
static const uint32_t g_gamelog_code[5] = { 0xe59f71bcu /* ldr r7, [pc, #0x1bc] */, 0xe1a06002u, 0xe1a05001u,
                                            0xe1a04000u, 0xe79f7007u /* ldr r7, [pc, r7] */ };

bool patches_game_log(const SoModule *scorpio) {
    if (!scorpio) return false;
    uintptr_t b = scorpio->base;
    if (!same_code(b + GAMELOG_SITE, g_gamelog_code, 5)) {
        LOGW("patch", "the game's own log is not switched on: the library is not the one it was written for");
        return false;
    }
    *(volatile uint32_t *)(b + GAMELOG_FLAG) = 1;
    LOGI("patch", "the game's own log is on");
    return true;
}

// ---- the sounds' thread ends ------------------------------------------------------------------------------
// When a town is opened the game makes its player of sounds anew. The old one's thread says "I am done" and only then looks into the player whether it has to delete it
// itself. By then who waited for it has deleted it: the thread reads from freed memory, and may delete it a second time. Here it looks first.
#define SOUND_END 0x12f5a98u
static const uint32_t g_sound_end[7] = { 0xe3a00000u /* mov r0, #0 */, 0xe5c90044u /* strb r0, [r9, #68] */, 0xe289001cu /* add r0, r9, #28 */, 0xeb0026ffu /* bl: "done" */,
                                         0xe5d90045u /* ldrb r0, [r9, #69] */, 0xe3500000u /* cmp r0, #0 */, 0x0a000005u /* beq: the end */ };
static const uint32_t g_sound_end_right[7] = { 0xe5d95045u /* ldrb r5, [r9, #69] */, 0xe3a00000u, 0xe5c90044u, 0xe289001cu, 0xeb0026feu, 0xe3550000u /* cmp r5, #0 */, 0x0a000005u };

// ---- EA's account ----------------------------------------------------------------------------------------------
// The friends' window has a page for EA's account. For the game our made-up player is one who has signed in, so its button signs him out: the key to the town is thrown away and
// the game starts anew from its title, with the town loaded a second time and what was done last not saved. (In a big town there is no memory for that: a crash.) Two more
// buttons lead to EA's sign-in, which nobody answers. Behind all of them the game looks first whether EA can be reached, and has a window for when it can't:
// "EA Network Unavailable". That is what they show now.
static const struct { uint32_t at, is, to; } g_accounts[] = {                 // (each is where it plays the button's sound and goes on; `to` is where that window is made)
    { 0x490658u, 0xe59f0328u, 0x490848u },       // the friends' map: sign in
    { 0x490734u, 0xeb1d6689u, 0x490848u },       // sign out
    { 0x518d48u, 0xebfd4a70u, 0x5198c8u },       // the friends' window: sign in
    { 0x5190d4u, 0xebfd498du, 0x5198c8u },       // sign out
    { 0x51ab28u, 0xebfd42f8u, 0x51bd30u },       // the list in it: sign out
    { 0x51ba60u, 0xebfd3f2au, 0x51bd30u },       // sign in
};
static bool accounts_stay(uintptr_t b) {
    enum { N = sizeof g_accounts / sizeof *g_accounts };
    for (int i = 0; i < N; i++) if (!same_code(b + g_accounts[i].at, &g_accounts[i].is, 1)) return false;
    for (int i = 0; i < N; i++) {
        const uint32_t go = 0xea000000u | ((g_accounts[i].to - g_accounts[i].at - 8) >> 2 & 0xffffffu);
        plat_code_write((void *)(b + g_accounts[i].at), &go, sizeof go);
        plat_flush_code((void *)(b + g_accounts[i].at), sizeof go);
    }
    return true;
}

void patches_apply(const SoModule *scorpio) {
    if (!scorpio) return;
    uintptr_t b = scorpio->base;
    if (same_code(b + RF_SITE, g_rf_original, 2)) {
        g_patch_rf_continue = b + RF_CONTINUE;
        g_patch_rf_return = b + RF_RETURN;
        so_hook_arm(b + RF_SITE, (void *)patch_receivefile_entry);
        LOGI("patch", "receiveFile guard in place");
    } else {
        LOGW("patch", "receiveFile guard not applied: the library is not the one it was written for");
    }
    if (same_code(b + THREAD_DTOR, g_thread_dtor, 9)) {
        g_thread_vtable = b + THREAD_DTOR + 16 + *(const uint32_t *)(b + THREAD_DTOR + 36) + 8;
        so_hook_arm(b + THREAD_DTOR, (void *)thread_destroy);
        LOGI("patch", "deleted threads are waited for");
    } else {
        LOGW("patch", "the wait for deleted threads is not applied: the library is not the one it was written for");
    }
    if (same_code(b + SOUND_END, g_sound_end, 7)) {
        plat_code_write((void *)(b + SOUND_END), g_sound_end_right, sizeof g_sound_end_right);
        plat_flush_code((void *)(b + SOUND_END), sizeof g_sound_end_right);
    } else {
        LOGW("patch", "the end of the sounds' thread is as the game has it: the library is not the one it was written for");
    }
    if (same_code(b + STEP_FAILED, g_step_failed, 6)) {
        g_row_step_failed = (void (*)(uint32_t *, int))(b + ROW_STEP_FAILED);
        g_step_failed_game = (void (*)(uint32_t *, int))so_hook_keep(b + STEP_FAILED, (void *)step_failed);
    }
    if (same_code(b + ANIMATION_SET, g_animation_code, 5))
        g_animation_set = (int (*)(void *, int))so_hook_keep(b + ANIMATION_SET, (void *)animation_set);
    if (!g_animation_set) LOGW("patch", "the guard for missing animations is not applied: the library is not the one it was written for");
    if (accounts_stay(b)) LOGI("patch", "the buttons for EA's account say that EA can't be reached");
    else LOGW("patch", "the buttons for EA's account are as the game has them: the library is not the one it was written for");
    if (!g_step_failed_game) LOGW("patch", "the guard for failed loading steps is not applied: the library is not the one it was written for");
}
