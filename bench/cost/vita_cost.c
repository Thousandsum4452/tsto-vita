// A plugin for qemu-arm: what the main thread's code would cost on a Vita. The PC's cache is far bigger than the Vita's, so the
// bench's own times hide everything that waits for memory (long lists, trees). This counts, for every 16 bytes of code, the instructions
// and what isn't in a first cache of 32 KB (4 ways, lines of 32 bytes) and a second one of 2 MB (16 ways).
//
// qemu needs to be built with plugins (Debian's isn't): the source of 8.2.2 from GitHub, then
//   ./configure --target-list=arm-linux-user --enable-plugins --disable-system --disable-docs --disable-tools && ninja -C build qemu-arm
//   gcc -O2 -shared -fPIC -o libvita_cost.so bench/cost/vita_cost.c -IQEMU/include/qemu $(pkg-config --cflags glib-2.0)
// COST_OUT=/tmp/cost.bin QEMU="QEMU/build/qemu-arm -plugin libvita_cost.so" PLAY=1 LIMIT=600 bench/run.sh DATA
// python3 bench/cost/report.py /tmp/cost.bin DATA PROGRAM
// After every long frame the bench says how many there were (run_game.c): what was counted up to there goes to /tmp/cost.bin.1, .2, ...
// COST_THREADS=others: all threads but the main one.
#include <qemu-plugin.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

QEMU_PLUGIN_EXPORT int qemu_plugin_version = QEMU_PLUGIN_VERSION;
typedef struct { uint64_t place, instructions, first, second; } Row;         // report.py reads these
typedef struct { Row *row; uint32_t n; } Part;                               // of a block of code
enum { ROWS = 1 << 20 };
static Row *g_rows;
static int g_others;                             // 1: count the other threads
#define COUNTS(cpu) (g_others ? (cpu) != 0 : (cpu) == 0)
static uint32_t g_l1[256][4], g_l2[4096][16], g_next1[256], g_next2[4096];

static Row *row_of(uint64_t pc) {
    pc &= ~15ull;
    uint32_t i = (uint32_t)(pc >> 4) * 2654435761u >> 12;
    while (g_rows[i].place && g_rows[i].place != pc) i = (i + 1) & (ROWS - 1);
    g_rows[i].place = pc;
    return &g_rows[i];
}
static void memory(unsigned cpu, qemu_plugin_meminfo_t info, uint64_t at, void *u) {
    (void)info;
    if (!COUNTS(cpu)) return;
    Row *r = u;
    uint32_t line = (uint32_t)(at >> 5) + 1, *set = g_l1[line & 255];
    for (int i = 0; i < 4; i++) if (set[i] == line) return;
    r->first++;
    set[g_next1[line & 255]++ & 3] = line;
    set = g_l2[line & 4095];
    for (int i = 0; i < 16; i++) if (set[i] == line) return;
    r->second++;
    set[g_next2[line & 4095]++ & 15] = line;
}
static void block_runs(unsigned cpu, void *u) { if (COUNTS(cpu)) for (Part *p = u; p->row; p++) p->row->instructions += p->n; }
static void block_made(qemu_plugin_id_t id, struct qemu_plugin_tb *t) {
    (void)id;
    size_t n = qemu_plugin_tb_n_insns(t);
    Part *p = calloc(n + 1, sizeof *p);
    int k = -1;
    for (size_t i = 0; i < n; i++) {
        struct qemu_plugin_insn *in = qemu_plugin_tb_get_insn(t, i);
        Row *r = row_of(qemu_plugin_insn_vaddr(in));
        if (k < 0 || p[k].row != r) p[++k].row = r;
        p[k].n++;
        qemu_plugin_register_vcpu_mem_cb(in, memory, QEMU_PLUGIN_CB_NO_REGS, QEMU_PLUGIN_MEM_RW, r);
    }
    qemu_plugin_register_vcpu_tb_exec_cb(t, block_runs, QEMU_PLUGIN_CB_NO_REGS, p);
}
static void write_rows(const char *more) {
    char path[300];
    snprintf(path, sizeof path, "%s%s", getenv("COST_OUT") ? getenv("COST_OUT") : "/tmp/cost.bin", more);
    FILE *f = fopen(path, "wb");
    for (int i = 0; f && i < ROWS; i++) {
        if (g_rows[i].instructions) fwrite(&g_rows[i], sizeof(Row), 1, f);
        g_rows[i].instructions = g_rows[i].first = g_rows[i].second = 0;     // (its place stays: the code made so far knows the row)
    }
    if (f) fclose(f);
}
static void end(qemu_plugin_id_t id, void *u) { (void)id; (void)u; write_rows(""); }
static void on_call(qemu_plugin_id_t id, unsigned cpu, int64_t number, uint64_t a, uint64_t b, uint64_t c, uint64_t d, uint64_t e, uint64_t f, uint64_t g, uint64_t h) {
    (void)id; (void)cpu; (void)c; (void)d; (void)e; (void)f; (void)g; (void)h;
    if (number != 96 || a != 0x5453) return;     // getpriority(0x5453, n): the bench's mark
    char more[16];
    snprintf(more, sizeof more, ".%u", (unsigned)b);
    write_rows(more);
}
QEMU_PLUGIN_EXPORT int qemu_plugin_install(qemu_plugin_id_t id, const qemu_info_t *info, int argc, char **argv) {
    (void)info; (void)argc; (void)argv;
    g_rows = calloc(ROWS, sizeof *g_rows);
    g_others = getenv("COST_THREADS") != NULL;
    qemu_plugin_register_vcpu_syscall_cb(id, on_call);
    qemu_plugin_register_vcpu_tb_trans_cb(id, block_made);
    qemu_plugin_register_atexit_cb(id, end, NULL);
    return 0;
}
