// A plugin for qemu-arm, as vita_cost.c, that also knows who called whom: what every function of the main thread costs with all it calls.
// It counts only between two marks of the bench (control: "part"), so loading isn't slowed down by it.
//
//   gcc -O2 -shared -fPIC -o libvita_tree.so bench/cost/vita_tree.c -IQEMU/include/qemu $(pkg-config --cflags glib-2.0)
// COST_OUT=/tmp/tree.bin QEMU="QEMU/build/qemu-arm -plugin libvita_tree.so" PLAY=1 LIMIT=600 bench/run.sh DATA
// python3 bench/cost/tree.py /tmp/tree.bin.2 DATA PROGRAM FRAMES       (what was counted between the marks 1 and 2)
#include <qemu-plugin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
typedef struct { uint32_t parent, place, calls, unused; uint64_t instructions, first, second; } Node;       // tree.py reads these
typedef struct { uint32_t place, n; } Block;
enum { NODES = 1 << 21, FRAMES = 4096, GAME = 0x60300000, GAME_END = GAME + 0x1d00000 };                 // GAME: where the bench puts the library
static Node *g_node;
static uint32_t g_nodes, *g_find;                // by parent and place
static struct { uint32_t back, node; } g_stack[FRAMES];
static uint32_t g_depth, g_now, g_back;          // g_back: a call was made, its return address
static int g_counts;
static uint32_t g_l1[256][4], g_l2[4096][16], g_next1[256], g_next2[4096];

static uint32_t node_of(uint32_t parent, uint32_t place) {
    uint32_t i = (parent * 2654435761u ^ place * 2246822519u) >> 10;
    for (; g_find[i]; i = (i + 1) & (2 * NODES - 1)) if (g_node[g_find[i]].parent == parent && g_node[g_find[i]].place == place) return g_find[i];
    if (g_nodes == NODES) return parent;
    g_node[g_nodes].parent = parent; g_node[g_nodes].place = place;
    return g_find[i] = g_nodes++;
}
static void memory(unsigned cpu, qemu_plugin_meminfo_t info, uint64_t at, void *u) {
    (void)info; (void)u;
    if (cpu || !g_counts) return;
    uint32_t line = (uint32_t)(at >> 5) + 1, *set = g_l1[line & 255];
    for (int i = 0; i < 4; i++) if (set[i] == line) return;
    g_node[g_now].first++;
    set[g_next1[line & 255]++ & 3] = line;
    set = g_l2[line & 4095];
    for (int i = 0; i < 16; i++) if (set[i] == line) return;
    g_node[g_now].second++;
    set[g_next2[line & 4095]++ & 15] = line;
}
static void block_runs(unsigned cpu, void *u) {
    if (cpu || !g_counts) return;
    const Block *b = u;
    if (g_back) {                                // (a call whose condition wasn't met comes out right behind itself)
        if (b->place != g_back && g_depth < FRAMES) {
            g_stack[g_depth].back = g_back; g_stack[g_depth++].node = g_now;
            g_now = node_of(g_now, b->place);
            g_node[g_now].calls++;
        }
        g_back = 0;
    } else for (uint32_t i = g_depth, least = g_depth > 6 ? g_depth - 6 : 0; i > least; i--) if (g_stack[i - 1].back == b->place) {
        g_depth = i - 1; g_now = g_stack[i - 1].node;
        break;
    }
    g_node[g_now].instructions += b->n;
}
static void call(unsigned cpu, void *u) { if (!cpu && g_counts) g_back = (uint32_t)(uintptr_t)u; }
static void block_made(qemu_plugin_id_t id, struct qemu_plugin_tb *t) {
    (void)id;
    const size_t n = qemu_plugin_tb_n_insns(t);
    Block *b = malloc(sizeof *b);
    b->place = (uint32_t)qemu_plugin_tb_vaddr(t); b->n = (uint32_t)n;
    qemu_plugin_register_vcpu_tb_exec_cb(t, block_runs, QEMU_PLUGIN_CB_NO_REGS, b);
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(t, i);
        qemu_plugin_register_vcpu_mem_cb(in, memory, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, NULL);
        const uint32_t at = (uint32_t)qemu_plugin_insn_vaddr(in);
        const size_t size = qemu_plugin_insn_size(in);
        uint32_t w = 0;
        memcpy(&w, qemu_plugin_insn_data(in), size < 4 ? size : 4);
        int is_call;
        if (size == 2) is_call = (w & 0xff80) == 0x4780;
        else if (at >= GAME && at < GAME_END) is_call = (w & 0x0f000000) == 0x0b000000 || (w & 0x0ffffff0) == 0x012fff30 || (w & 0xfe000000) == 0xfa000000;
        else is_call = (w & 0xf800) == 0xf000 && (w >> 16 & 0xc000) == 0xc000 && (w & 0xfd70f000) != 0xf550f000;     // (that one is pld, in the C library's memcpy)
        if (is_call) qemu_plugin_register_vcpu_insn_exec_cb(in, call, QEMU_PLUGIN_CB_NO_REGS, (void *)(uintptr_t)(at + size));
    }
}
static void on_call(qemu_plugin_id_t id, unsigned cpu, int64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    (void)id; (void)cpu; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h;
    if (number != 96 || a != 0x5453) return;     // getpriority(0x5453, n): the bench's mark
    char path[300];
    snprintf(path, sizeof path, "%s.%u", getenv("COST_OUT") ? getenv("COST_OUT") : "/tmp/tree.bin", (unsigned)b);
    FILE *out = g_counts ? fopen(path, "wb") : NULL;
    if (out) { fwrite(g_node, sizeof *g_node, g_nodes, out); fclose(out); }
    for (uint32_t i = 0; i < g_nodes; i++) { g_node[i].instructions = g_node[i].first = g_node[i].second = 0; g_node[i].calls = 0; }
    g_counts = 1;
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv) {
    (void)info; (void)argc; (void)argv;
    g_node = calloc(NODES, sizeof *g_node);
    g_find = calloc(2 * NODES, sizeof *g_find);
    g_nodes = 2;                                 // 0: nothing, 1: what was running when it began
    g_now = 1;
    qemu_plugin_register_vcpu_syscall_cb(id, on_call);
    qemu_plugin_register_vcpu_tb_trans_cb(id, block_made);
    return 0;
}
