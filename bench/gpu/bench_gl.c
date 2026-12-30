// The real vitaGL on the PC bench, part 5: what main_vita.c does with the graphics, for bench/run_game.c.
#include "bench_gl.h"
#include "gpu.h"
#include "../../src/core/log.h"
#include "../../src/core/settings.h"
#include "../../src/gfx/batch.h"
#include "../../src/gfx/gl_vita.h"
#include "../../src/gfx/shaders.h"
#include "../../src/platform/memory.h"
#include "../../src/platform/platform.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <vitaGL.h>

extern const SymEntry g_gl_vita_syms[];

void bench_gl_register(void) {
    sym_override_table(g_gl_vita_syms);
    sym_override_table(g_shader_syms);
    batch_install();
}

void bench_gl_start(void) {
    gl_keep_fast();
    vglSetCircularPoolSize(VERTICES_MB << 20);
    vglInitExtended(0, bench_real_width, bench_real_height, KEEP_FREE_MB << 20, SCE_GXM_MULTISAMPLE_NONE);
    gl_screen(bench_width, bench_height, bench_real_width, bench_real_height);
    gl_squeeze(settings_number("squeezed-pictures", 0) != 0);
    if (!getenv("BENCH_LATE_SHADERS")) shaders_prepare();          // set: only when the game asks, as in 0.2.4
}

static uint32_t g_drawn_most;
// After every frame. BENCH_PICTURES=5: a picture every 5 seconds, <data>/picture-001.ppm and so on
void bench_gl_frame(void) {
    static uint64_t last;
    static int n, every = -1;
    batch_end_frame();
    if (every < 0) every = getenv("BENCH_PICTURES") ? atoi(getenv("BENCH_PICTURES")) : 0;
    extern uint8_t *circular_data_pool[], *circular_data_pool_ptr[];         // vitaGL's room for what is drawn in one frame
    extern int vgl_circular_idx;
    const uint32_t used = (uint32_t)(circular_data_pool_ptr[vgl_circular_idx] - circular_data_pool[vgl_circular_idx]);
    if (used > g_drawn_most) g_drawn_most = used;
    vglSwapBuffers(GL_FALSE);
    uint64_t now = plat_ms();
    if (every && now - last >= (uint64_t)every * 1000) {
        char path[300];
        last = now;
        snprintf(path, sizeof path, "%s/picture-%03d.ppm", plat_data_dir(), ++n);
        LOGI("bench", "picture %d", n);
        gpu_want_picture(path);
    }
}

static void *by_the_clock(void *u) {
    int every = (int)(intptr_t)u;
    for (int n = 1;; n++) {
        char path[300];
        plat_sleep_ms((unsigned)every * 1000);
        snprintf(path, sizeof path, "%s/menu-%03d.ppm", plat_data_dir(), n);
        gpu_want_picture(path);
    }
    return NULL;
}
void bench_gl_pictures(void) {
    pthread_t t;
    const char *every = getenv("BENCH_PICTURES");
    if (every && pthread_create(&t, NULL, by_the_clock, (void *)(intptr_t)atoi(every)) == 0) unsetenv("BENCH_PICTURES");
    g_gpu_drawing = true;                        // the menu wants the game's picture as well: that ends with the first one saved
}

unsigned bench_gl_video_free(void) { return (unsigned)vglMemFree(VGL_MEM_VRAM); }
void bench_gl_report(char *s, size_t n) {
    snprintf(s, n, "draws %lu (%lu vertices), clears %lu, programs %lu (%lu layouts), shaders %lu (%lu failed), problems %u; a frame's vertices %u KB at most; free for textures: video %u MB, main %u MB",
             g_gpu.draws, g_gpu.vertices, g_gpu.clears, g_gpu.programs, g_gpu.layouts, g_gpu.compiles, g_gpu.compiles_failed, g_gpu_problems, g_drawn_most >> 10,
             (unsigned)(vglMemFree(VGL_MEM_VRAM) >> 20), (unsigned)(vglMemFree(VGL_MEM_RAM) >> 20));
}
