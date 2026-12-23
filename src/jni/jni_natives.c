// Calling the game's Java entry points (what Java would call: Java_com_ea_simpsons_ScorpioJNI_init...).
// An entry point is either registered by the game with RegisterNatives() or exported under its JNI
// name. The game's code uses Android's softfp convention; the entry points we call take only ints,
// longs and objects (checked against the game's Java code), which both conventions pass alike, so a
// call is made by laying the arguments out as 32-bit words exactly as the callee will read them.
#include "jni.h"
#include "../core/log.h"
#include "../loader/so_loader.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct NativeReg { char *cls, *name, *sig; void *fn; struct NativeReg *next; } NativeReg;
static NativeReg *g_natives;

void jni_register_native(const char *cls, const char *name, const char *sig, void *fn) {
    NativeReg *r = calloc(1, sizeof *r);
    r->cls = strdup(cls);
    r->name = strdup(name);
    r->sig = strdup(sig);
    r->fn = fn;
    r->next = g_natives;
    g_natives = r;
    LOGD("jni", "native %s.%s%s registered", cls, name, sig);
}

// JNI's name mangling: '/' -> '_', '_' -> "_1", ';' -> "_2", '[' -> "_3", any other character that is not a
// letter or digit -> "_0" and its four hex digits ('$' of an inner class -> "_00024")
static void mangle(const char *in, char *out, size_t n, bool stop_at_paren) {
    size_t k = 0;
    for (; *in && k + 7 < n; in++) {
        char c = *in;
        if (stop_at_paren && c == ')') break;
        if (c == '(') continue;
        if (c == '/') out[k++] = '_';
        else if (c == '_') { out[k++] = '_'; out[k++] = '1'; }
        else if (c == ';') { out[k++] = '_'; out[k++] = '2'; }
        else if (c == '[') { out[k++] = '_'; out[k++] = '3'; }
        else if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) out[k++] = c;
        else k += (size_t)snprintf(out + k, n - k, "_0%04x", (unsigned char)c);
    }
    out[k] = 0;
}

const char *jni_native_name(const char *cls, const char *name, char *out, size_t n) {
    char mc[256], mn[128];
    mangle(cls, mc, sizeof mc, false);
    mangle(name, mn, sizeof mn, false);
    snprintf(out, n, "Java_%s_%s", mc, mn);
    return out;
}

static void *find_native(const char *cls, const char *name, const char *sig) {
    for (NativeReg *r = g_natives; r; r = r->next)
        if (!strcmp(r->cls, cls) && !strcmp(r->name, name) && (!sig || !strcmp(r->sig, sig))) return r->fn;
    char mc[256], mn[128], ms[256], sym[700];
    void *fn = so_symbol_any(jni_native_name(cls, name, sym, sizeof sym));
    if (!fn && sig) {                              // overloaded form: ..._name__<argument types>
        mangle(cls, mc, sizeof mc, false);
        mangle(name, mn, sizeof mn, false);
        mangle(sig, ms, sizeof ms, true);
        snprintf(sym, sizeof sym, "Java_%s_%s__%s", mc, mn, ms);
        fn = so_symbol_any(sym);
    }
    return fn;
}


const char *jni_native_sig(const char *cls, const char *name) {
    for (NativeReg *r = g_natives; r; r = r->next)
        if (!strcmp(r->cls, cls) && !strcmp(r->name, name)) return r->sig;
    return NULL;
}

typedef uint64_t (*WordsFn)(uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t,
                            uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);

// Lays the arguments out as 32-bit words (env and the class or object first) and calls fn.
static bool call_words(void *fn, void *second, const char *cls, const char *name, const char *sig, jvalue *ret,
                       va_list ap) {
    uint32_t w[16] = {0};
    int k = 0;
    w[k++] = (uint32_t)(uintptr_t)jni_env();
    w[k++] = (uint32_t)(uintptr_t)second;
    const char *p = sig + 1;
    while (*p && *p != ')') {
        char t = *p;
        while (*p == '[') p++;
        if (*p == 'L') p = strchr(p, ';');
        p++;
        if (t == 'J' || t == 'D') {               // 64-bit: an even register pair / 8-aligned stack slot
            if (k & 1) k++;
            uint64_t v = t == 'J' ? (uint64_t)va_arg(ap, int64_t) : 0;
            if (t == 'D') { double d = va_arg(ap, double); memcpy(&v, &d, 8); }
            if (k + 1 >= 16) break;
            w[k++] = (uint32_t)v;
            w[k++] = (uint32_t)(v >> 32);
        } else if (t == 'F') {
            float f = (float)va_arg(ap, double);
            memcpy(&w[k++], &f, 4);
        } else if (t == 'L' || t == '[') {
            w[k++] = (uint32_t)(uintptr_t)va_arg(ap, void *);
        } else {
            w[k++] = (uint32_t)va_arg(ap, int);
        }
        if (k >= 16) { LOGE("jni", "%s.%s: too many arguments", cls, name); return false; }
    }
    LOGD("jni", "-> %s.%s", cls, name);
    uint64_t r = ((WordsFn)fn)(w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], w[12], w[13], w[14], w[15]);
    LOGD("jni", "<- %s.%s", cls, name);
    if (ret) {
        const char *rt = strchr(sig, ')') + 1;
        ret->j = 0;
        switch (*rt) {
        case 'J': case 'D': ret->j = (jlong)r; break;
        case 'V': break;
        case 'L': case '[': ret->l = (jobject)(uintptr_t)(uint32_t)r; break;
        default: ret->i = (jint)(uint32_t)r; break;
        }
    }
    return true;
}

bool jni_call_static(const char *cls, const char *name, const char *sig, jvalue *ret, ...) {
    void *fn = find_native(cls, name, sig);
    if (!fn) { LOGW("jni", "the game has no entry point %s.%s%s", cls, name, sig); return false; }
    va_list ap;
    va_start(ap, ret);
    bool ok = call_words(fn, jni_find_class(cls), cls, name, sig, ret, ap);
    va_end(ap);
    return ok;
}

bool jni_call_method(jobject self, const char *cls, const char *name, const char *sig, jvalue *ret, ...) {
    void *fn = find_native(cls, name, sig);
    if (!fn) { LOGW("jni", "the game has no entry point %s.%s%s", cls, name, sig); return false; }
    va_list ap;
    va_start(ap, ret);
    bool ok = call_words(fn, self, cls, name, sig, ret, ap);
    va_end(ap);
    return ok;
}
