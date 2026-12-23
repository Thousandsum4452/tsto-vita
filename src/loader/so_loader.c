#include "so_loader.h"
#include "symbols.h"
#include "../platform/platform.h"
#include "../core/log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PAGE 0x1000u
#define ALIGN_UP(x, a) (((x) + (a) - 1) & ~(uintptr_t)((a) - 1))

static SoModule *g_mods;
static uintptr_t g_next_addr;

// ---- "missing" stubs ---------------------------------------------------------------------------
// One 16-byte ARM thunk per missing import: r12 = its number, then jump to so_missing_trampoline
// (trampoline.S), which calls so_missing_called() and returns 0 to the game.
#define MAX_MISSING 2048
static uint32_t *g_thunks;                       // code area, MAX_MISSING * 4 words
static const char *g_missing_name[MAX_MISSING];
static unsigned char g_missing_seen[MAX_MISSING];
static int g_nmissing;
extern void so_missing_trampoline(void);

int so_missing_called(int idx) {
    if (idx >= 0 && idx < g_nmissing && !g_missing_seen[idx]) {
        g_missing_seen[idx] = 1;
        LOGW("missing", "the game called %s, which has no stand-in yet (returned 0)", g_missing_name[idx]);
    }
    return 0;
}

static bool ensure_thunk_area(void) {
    if (g_thunks) return true;
    if (!g_next_addr) g_next_addr = plat_image_area();
    size_t size = ALIGN_UP(MAX_MISSING * 16, PAGE);
    if (!plat_map_code(g_next_addr, size)) { LOGE("loader", "cannot map the stub area at %#x", (unsigned)g_next_addr); return false; }
    g_thunks = (uint32_t *)g_next_addr;
    g_next_addr = ALIGN_UP(g_next_addr + size, 0x100000);
    return true;
}

static void *missing_stub(const char *name) {
    for (int i = 0; i < g_nmissing; i++) if (!strcmp(g_missing_name[i], name)) return &g_thunks[i * 4];
    if (g_nmissing >= MAX_MISSING - 64 || !ensure_thunk_area()) return NULL;
    int i = g_nmissing++;
    g_missing_name[i] = name;
    uint32_t code[4] = { 0xe59fc000u /* ldr r12, [pc] */, 0xe59ff000u /* ldr pc, [pc] */, (uint32_t)i, (uint32_t)(uintptr_t)so_missing_trampoline };
    plat_code_write(&g_thunks[i * 4], code, sizeof code);
    plat_flush_code(&g_thunks[i * 4], sizeof code);
    return &g_thunks[i * 4];
}

// Data imports nobody provides point at zeroed memory instead (reading code bytes would be worse).
static void *missing_data(const char *name) {
    LOGW("missing", "data symbol %s has no stand-in (points to zeros)", name);
    return calloc(1, 256);
}

// ---- loading -----------------------------------------------------------------------------------
static bool in_code(const SoModule *m, uintptr_t a) { return a >= m->base && a < m->base + m->code_size; }

static void write_word(const SoModule *m, uintptr_t addr, uint32_t value) {
    if (in_code(m, addr)) plat_code_write((void *)addr, &value, 4);
    else *(uint32_t *)addr = value;
}

SoModule *so_load(const char *name, const void *file, size_t size) {
    const Elf32_Ehdr *eh = file;
    if (size < sizeof *eh || memcmp(eh->e_ident, "\x7f" "ELF", 4) || eh->e_ident[4] != 1 || eh->e_machine != EM_ARM) {
        LOGE("loader", "%s is not a 32-bit ARM library", name); return NULL;
    }
    const Elf32_Phdr *ph = (const Elf32_Phdr *)((const char *)file + eh->e_phoff);
    uintptr_t end = 0, code_end = 0;
    for (int i = 0; i < eh->e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        if (ph[i].p_offset + ph[i].p_filesz > size) { LOGE("loader", "%s is cut short", name); return NULL; }
        if (ph[i].p_vaddr + ph[i].p_memsz > end) end = ph[i].p_vaddr + ph[i].p_memsz;
        if (ph[i].p_flags & PF_X) {
            if (ph[i].p_vaddr != 0 || code_end) { LOGE("loader", "%s: unexpected code layout", name); return NULL; }
            code_end = ph[i].p_memsz;
        }
    }
    if (!code_end) { LOGE("loader", "%s has no code segment", name); return NULL; }
    if (!ensure_thunk_area()) return NULL;

    SoModule *m = calloc(1, sizeof *m);
    snprintf(m->name, sizeof m->name, "%s", name);
    m->base = g_next_addr;
    m->code_size = ALIGN_UP(code_end, PAGE);
    m->span = ALIGN_UP(end, PAGE);
    for (int i = 0; i < eh->e_phnum; i++)    // data must not share a page with code
        if (ph[i].p_type == PT_LOAD && !(ph[i].p_flags & PF_X) && (ph[i].p_vaddr & ~(PAGE - 1)) < m->code_size) {
            LOGE("loader", "%s: data shares a page with code", name); free(m); return NULL;
        }
    if (!plat_map_code(m->base, m->code_size) || (m->span > m->code_size && !plat_map_data(m->base + m->code_size, m->span - m->code_size))) {
        LOGE("loader", "%s: cannot map %u KB at %#x", name, (unsigned)(m->span / 1024), (unsigned)m->base); free(m); return NULL;
    }
    if (m->span > m->code_size) memset((void *)(m->base + m->code_size), 0, m->span - m->code_size);
    for (int i = 0; i < eh->e_phnum; i++) {
        const Elf32_Phdr *p = &ph[i];
        if (p->p_type == PT_LOAD) {
            void *dst = (void *)(m->base + p->p_vaddr);
            if (p->p_flags & PF_X) plat_code_write(dst, (const char *)file + p->p_offset, p->p_filesz);
            else memcpy(dst, (const char *)file + p->p_offset, p->p_filesz);   // the rest (.bss) is already zero
        } else if (p->p_type == PT_DYNAMIC) {
            m->dynamic = (const Elf32_Dyn *)(m->base + p->p_vaddr);
        } else if (p->p_type == PT_ARM_EXIDX) {
            m->exidx = m->base + p->p_vaddr; m->exidx_count = p->p_memsz / 8;
        }
    }
    if (!m->dynamic) { LOGE("loader", "%s has no dynamic section", name); free(m); return NULL; }
    size_t relsz = 0, pltsz = 0, initsz = 0, finisz = 0;
    for (const Elf32_Dyn *d = m->dynamic; d->d_tag != DT_NULL; d++) {
        uintptr_t a = m->base + d->d_un.d_ptr;
        switch (d->d_tag) {
        case DT_STRTAB: m->strtab = (const char *)a; break;
        case DT_SYMTAB: m->syms = (const Elf32_Sym *)a; break;
        case DT_HASH: m->hash = (const uint32_t *)a; break;
        case DT_REL: m->rel = (const Elf32_Rel *)a; break;
        case DT_RELSZ: relsz = d->d_un.d_val; break;
        case DT_JMPREL: m->jmprel = (const Elf32_Rel *)a; break;
        case DT_PLTRELSZ: pltsz = d->d_un.d_val; break;
        case DT_INIT: m->init_fn = (void (*)(void))a; break;
        case DT_INIT_ARRAY: m->init_array = (void (**)(void))a; break;
        case DT_INIT_ARRAYSZ: initsz = d->d_un.d_val; break;
        case DT_FINI_ARRAY: m->fini_array = (void (**)(void))a; break;
        case DT_FINI_ARRAYSZ: finisz = d->d_un.d_val; break;
        case DT_TEXTREL: LOGW("loader", "%s has text relocations", name); break;
        }
    }
    m->nrel = relsz / sizeof(Elf32_Rel); m->njmprel = pltsz / sizeof(Elf32_Rel);
    m->ninit = initsz / 4; m->nfini = finisz / 4;
    m->nsyms = m->hash ? m->hash[1] : 0;
    if (!m->strtab || !m->syms || !m->hash) { LOGE("loader", "%s: no symbol table / hash", name); free(m); return NULL; }

    g_next_addr = ALIGN_UP(m->base + m->span, 0x100000);
    SoModule **tail = &g_mods; while (*tail) tail = &(*tail)->next; *tail = m;
    LOGI("loader", "%s at %#x: %u KB code, %u KB data, %u symbols", name, (unsigned)m->base,
         (unsigned)(m->code_size / 1024), (unsigned)((m->span - m->code_size) / 1024), (unsigned)m->nsyms);
    return m;
}

// ---- symbols -----------------------------------------------------------------------------------
static uint32_t elf_hash(const char *s) {
    uint32_t h = 0, g;
    while (*s) { h = (h << 4) + (unsigned char)*s++; g = h & 0xf0000000u; if (g) h ^= g >> 24; h &= ~g; }
    return h;
}

void *so_symbol(const SoModule *m, const char *name) {
    if (!m || !m->hash) return NULL;
    uint32_t nbucket = m->hash[0];
    const uint32_t *bucket = m->hash + 2, *chain = bucket + nbucket;
    for (uint32_t i = bucket[elf_hash(name) % nbucket]; i; i = chain[i]) {
        const Elf32_Sym *s = &m->syms[i];
        int bind = ELF32_ST_BIND(s->st_info);
        if (s->st_shndx != SHN_UNDEF && (bind == STB_GLOBAL || bind == STB_WEAK) && !strcmp(m->strtab + s->st_name, name))
            return (void *)(m->base + s->st_value);
    }
    return NULL;
}

void *so_symbol_any(const char *name) {
    for (const SoModule *m = g_mods; m; m = m->next) { void *p = so_symbol(m, name); if (p) return p; }
    return NULL;
}

const SoModule *so_module_at(uintptr_t a) {
    for (const SoModule *m = g_mods; m; m = m->next) if (a >= m->base && a < m->base + m->span) return m;
    return NULL;
}
const SoModule *so_modules(void) { return g_mods; }

// What an import resolves to: our stand-in first (we are the system libraries), then the other
// loaded libraries (libc++_shared.so's C++ runtime), else a "missing" stub.
static uintptr_t resolve(SoModule *m, uint32_t idx, bool is_call) {
    const Elf32_Sym *s = &m->syms[idx];
    if (s->st_shndx != SHN_UNDEF) return m->base + s->st_value;
    const char *name = m->strtab + s->st_name;
    void *p = sym_lookup(name);
    if (!p) for (const SoModule *o = g_mods; o && !p; o = o->next) if (o != m) p = so_symbol(o, name);
    if (p) return (uintptr_t)p;
    if (ELF32_ST_BIND(s->st_info) == STB_WEAK) return 0;
    m->missing++;
    LOGD("missing", "%s: no stand-in for %s", m->name, name);
    if (!is_call && ELF32_ST_TYPE(s->st_info) == STT_OBJECT) return (uintptr_t)missing_data(name);
    return (uintptr_t)missing_stub(name);
}

static bool apply(SoModule *m, const Elf32_Rel *r, size_t n) {
    for (size_t i = 0; i < n; i++) {
        uint32_t type = ELF32_R_TYPE(r[i].r_info), si = ELF32_R_SYM(r[i].r_info);
        uintptr_t where = m->base + r[i].r_offset;
        switch (type) {
        case R_ARM_NONE: break;
        case R_ARM_RELATIVE: write_word(m, where, *(uint32_t *)where + (uint32_t)m->base); break;
        case R_ARM_ABS32: write_word(m, where, *(uint32_t *)where + (uint32_t)resolve(m, si, false)); break;
        case R_ARM_GLOB_DAT: write_word(m, where, (uint32_t)resolve(m, si, false)); break;
        case R_ARM_JUMP_SLOT: write_word(m, where, (uint32_t)resolve(m, si, true)); break;
        default: LOGE("loader", "%s: relocation type %u not handled", m->name, (unsigned)type); return false;
        }
    }
    return true;
}

bool so_link(SoModule *m) {
    if (!apply(m, m->rel, m->nrel) || !apply(m, m->jmprel, m->njmprel)) return false;
    plat_flush_code((void *)m->base, m->code_size);
    LOGI("loader", "%s linked: %u relocations, %d imports without a stand-in", m->name, (unsigned)(m->nrel + m->njmprel), m->missing);
    return true;
}

void so_run_constructors(SoModule *m) {
    if (m->init_fn) m->init_fn();
    for (size_t i = 0; i < m->ninit; i++) {
        void (*f)(void) = m->init_array[i];
        if (f && f != (void (*)(void))-1) f();
    }
    LOGI("loader", "%s: %u constructors ran", m->name, (unsigned)m->ninit);
}

// ---- hooks ---------------------------------------------------------------------------------------
void so_hook_arm(uintptr_t addr, void *fn) {
    uint32_t code[2] = { 0xe51ff004u /* ldr pc, [pc, #-4] */, (uint32_t)(uintptr_t)fn };
    plat_code_write((void *)addr, code, sizeof code);
    plat_flush_code((void *)addr, sizeof code);
}

// The originals' first instructions and a jump to their third live in the last places of the stub area.
void *so_hook_keep(uintptr_t addr, void *fn) {
    static int kept;
    if (!ensure_thunk_area() || g_nmissing >= MAX_MISSING - kept - 1) return NULL;
    uint32_t *way = &g_thunks[(MAX_MISSING - ++kept) * 4];
    const uint32_t *old = (const uint32_t *)addr;
    uint32_t code[4] = { old[0], old[1], 0xe51ff004u /* ldr pc, [pc, #-4] */, (uint32_t)addr + 8 };
    plat_code_write(way, code, sizeof code);
    plat_flush_code(way, sizeof code);
    so_hook_arm(addr, fn);
    return way;
}

const char *so_describe(uintptr_t a, char *buf, size_t n) {
    const SoModule *m = so_module_at(a);
    if (!m) { snprintf(buf, n, "%#x", (unsigned)a); return buf; }
    uint32_t off = (uint32_t)(a - m->base), best = 0; const char *bn = NULL;
    for (uint32_t i = 0; i < m->nsyms; i++) {
        const Elf32_Sym *s = &m->syms[i];
        uint32_t v = s->st_value & ~1u;
        if (s->st_shndx != SHN_UNDEF && v <= off && v >= best && ELF32_ST_TYPE(s->st_info) == STT_FUNC) { best = v; bn = m->strtab + s->st_name; }
    }
    // The offset in the library is what finds the place again; an exported name is only shown when
    // it is close enough to be the function itself.
    if (bn && off - best < 0x2000) snprintf(buf, n, "%s+%#x (%s+%#x)", m->name, (unsigned)off, bn, (unsigned)(off - best));
    else snprintf(buf, n, "%s+%#x", m->name, (unsigned)off);
    return buf;
}
