// MENU=1 (with GPU=1): the Vita's own menu code (src/platform/vita/menu.c, watch.c, screen.c) in the bench's game. Here is what
// it needs of the console: buttons and fingers as BENCH_PRESS or the remote control (bench/control.h) say, the display.
//   BENCH_PRESS="5:down 6.5:yes"      seconds after the towns came on the screen
#include "gpu.h"
#include "../control.h"
#include "../../src/platform/platform.h"
#include "../../src/platform/vita/menu.h"
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <psp2/touch.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int _newlib_heap_size_user = 240 << 20;
static SceDisplayFrameBuf g_now;
void bench_display_set(const SceDisplayFrameBuf *fb);
void bench_display_set(const SceDisplayFrameBuf *fb) { g_now = *fb; }        // (from system.c)
int sceDisplayGetFrameBuf(SceDisplayFrameBuf *fb, SceDisplaySetBufSync sync) { (void)sync; *fb = g_now; return 0; }
int sceDisplayWaitVblankStart(void) { plat_sleep_ms(16); return 0; }

static uint64_t g_asked_for_fingers;
int sceCtrlPeekBufferPositive(int port, SceCtrlData *pad, int n) {
    static const struct { const char *name; unsigned b; } names[] = { { "up", SCE_CTRL_UP }, { "down", SCE_CTRL_DOWN }, { "yes", SCE_CTRL_CROSS }, { "back", SCE_CTRL_CIRCLE },
        { "new", SCE_CTRL_SQUARE }, { "copy", SCE_CTRL_TRIANGLE }, { "delete", SCE_CTRL_SELECT }, { "start", SCE_CTRL_START }, { "right", SCE_CTRL_RIGHT } };
    static const unsigned held[PAD_BUTTONS] = { SCE_CTRL_UP, SCE_CTRL_RIGHT, SCE_CTRL_DOWN, SCE_CTRL_LEFT, SCE_CTRL_CROSS, SCE_CTRL_CIRCLE, SCE_CTRL_SQUARE, SCE_CTRL_TRIANGLE,
        SCE_CTRL_LTRIGGER, SCE_CTRL_RTRIGGER, SCE_CTRL_SELECT, SCE_CTRL_START };
    static uint64_t since;
    (void)port; (void)n;
    memset(pad, 0, sizeof *pad);
    pad->timeStamp = plat_us();
    pad->lx = pad->ly = pad->rx = pad->ry = 128;
    if (plat_ms() - g_asked_for_fingers > 200) control_menu();               // (a menu that waits for its buttons to be let go)
    const PadState now = control_pad();          // bench/control.sh "hold 100 cross"
    for (int i = 0; i < PAD_BUTTONS; i++) if (now.held & 1u << i) pad->buttons |= held[i];
    if (!since) { if (!menu_is_open()) return 1; since = plat_ms(); }
    double t = (double)(plat_ms() - since) / 1000, at;
    char name[16];
    int used;
    for (const char *p = getenv("BENCH_PRESS"); p && sscanf(p, " %lf:%15s%n", &at, name, &used) == 2; p += used)
        for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(names[i].name, name) && t >= at && t < at + 0.15) pad->buttons |= names[i].b;
    return 1;
}
// Only the menus ask for fingers here, so this is where the file for them goes on
int sceTouchPeek(SceUInt32 port, SceTouchData *d, SceUInt32 n) {
    int x, y;
    (void)port; (void)n;
    g_asked_for_fingers = plat_ms();
    control_menu();
    memset(d, 0, sizeof *d);
    d->timeStamp = plat_us();
    if (control_touch(&x, &y)) { d->reportNum = 1; d->report[0].x = (SceInt16)(x * 2); d->report[0].y = (SceInt16)(y * 2); }
    return 1;
}
int scePowerGetBatteryLifePercent(void) { return 84; }
int scePowerIsBatteryCharging(void) { return 0; }
int sceDisplayGetVcount(void) { return (int)(plat_us() * 60 / 1000000); }
int sceKernelGetSystemInfo(SceKernelSystemInfo *info) { memset(info->cpuInfo, 0, sizeof info->cpuInfo); return 0; }
int sceKernelPowerTick(SceKernelPowerTickType t) { (void)t; return 0; }
int sceKernelDelayThread(SceUInt us) { plat_sleep_ms(us / 1000); return 0; }
int sceKernelChangeThreadPriority(SceUID t, int p) { (void)t; (void)p; return 0; }
int sceKernelGetThreadId(void) { return 1; }
SceUID sceKernelFindMemBlockByAddr(const void *a, SceSize n) { (void)a; (void)n; return -1; }
int sceKernelExitProcess(int r) { printf("the app ended itself\n"); fflush(stdout); _Exit(r); }
