#include "crash.h"
#include "log.h"
#include "../loader/so_loader.h"
#include "../platform/platform.h"
#include <stdbool.h>
#include <stdio.h>

static const char *where(uint32_t a, char *buf, size_t n) {
    if (so_module_at(a)) return so_describe(a, buf, n);
    snprintf(buf, n, "%#x", a);
    return buf;
}

static bool readable(uint32_t a) { return !(a & 3) && plat_readable(a); }

// The name of the C++ class of the object at a, as the compiler writes it ("8Building"), or NULL. An object starts with the
// address of its class's functions; the word before those leads to the class's name.
static const char *class_at(uint32_t a) {
    if (!readable(a)) return NULL;
    uint32_t functions = *(const uint32_t *)(uintptr_t)a;
    const SoModule *m = so_module_at(functions);
    if (!m || (functions & 3) || !so_module_at(functions - 4)) return NULL;
    uint32_t type = ((const uint32_t *)(uintptr_t)functions)[-1];
    if (!so_module_at(type) || (type & 3) || !so_module_at(type + 4)) return NULL;
    uint32_t name = ((const uint32_t *)(uintptr_t)type)[1];
    if (!so_module_at(name)) return NULL;
    const char *s = (const char *)(uintptr_t)name;
    return (*s >= '1' && *s <= '9') || *s == 'N' ? s : NULL;
}

void crash_report(const CrashInfo *c) {
    char b1[160], b2[160];
    LOGE("crash", "%s at %s (fault address %#x)", c->what, where(c->r[15], b1, sizeof b1), c->fault_addr);
    LOGE("crash", "called from %s", where(c->r[14], b2, sizeof b2));
    for (int i = 0; i < 16; i += 4)
        LOGE("crash", "r%-2d %08x  r%-2d %08x  r%-2d %08x  r%-2d %08x", i, c->r[i], i + 1, c->r[i + 1], i + 2, c->r[i + 2], i + 3, c->r[i + 3]);
    for (int i = 0; i < 13; i++) {
        const char *name = class_at(c->r[i]);
        if (name) LOGE("crash", "r%d is the game's %.100s", i, name);
    }
    // The game's ARM code keeps a frame chain: fp points at the caller's saved fp, the return address above it.
    // Never read past the top of the stack: that page isn't there and the report itself would fault.
    uint32_t sp0 = c->r[13], end = (uint32_t)plat_stack_end(sp0);
    if (!end || end < sp0) end = (sp0 | 0xfff) + 1;
    uint32_t fp = c->r[11];
    for (int depth = 0; depth < 32 && fp >= sp0 && fp + 8 <= end && !(fp & 3); depth++) {
        uint32_t prev = ((const uint32_t *)(uintptr_t)fp)[0], lr = ((const uint32_t *)(uintptr_t)fp)[1];
        if (!so_module_at(lr & ~1u)) break;
        LOGE("crash", "  frame %d: %s", depth, where(lr, b1, sizeof b1));
        if (prev <= fp) break;
        fp = prev;
    }
    // Return addresses into the game's code on the stack, newest first
    const uint32_t *sp = (const uint32_t *)(uintptr_t)c->r[13];
    int found = 0;
    for (int i = 0; i < 2048 && found < 24 && sp0 + 4u * (uint32_t)i + 4 <= end; i++) {
        uint32_t v = sp[i];
        if (so_module_at(v & ~1u)) { LOGE("crash", "  stack[%d] %s", i, where(v, b1, sizeof b1)); found++; }
    }
    log_flush();
}
