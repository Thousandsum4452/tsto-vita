// The JNIEnv and JavaVM function tables, over a small object model (see jni.h).
//
// Every function here is called by the game, so every one is marked SFP: the game passes and
// returns float/double in integer registers (Android's softfp), we would otherwise expect them in
// VFP registers. Parameter lists are fixed by the JNI specification, hence unused parameters.
#pragma GCC diagnostic ignored "-Wunused-parameter"
#include "jni.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

#define OBJ_MAGIC 0x4A4F424Au                     // "JOBJ"

static pthread_mutex_t g_jni;                     // recursive; guards objects, classes and IDs

static void lock(void) { pthread_mutex_lock(&g_jni); }
static void unlock(void) { pthread_mutex_unlock(&g_jni); }

bool jni_is_ours(const void *p) {
    // Only ever asked about pointers the game hands back; reading 4 bytes there is safe for ours
    // and for any other valid pointer.
    return p && ((uintptr_t)p & 3) == 0 && ((const struct JObj *)p)->magic == OBJ_MAGIC;
}

// ---- local references (per thread) -------------------------------------------------------------------
typedef struct { jobject *refs; int n, cap; int marks[64]; int nmarks; } LocalRefs;
static pthread_key_t g_local_key;

static LocalRefs *locals(void) {
    LocalRefs *l = pthread_getspecific(g_local_key);
    if (!l) {
        l = calloc(1, sizeof *l);
        pthread_setspecific(g_local_key, l);
    }
    return l;
}

static void obj_unref(jobject o);

static jobject local_add(jobject o) {            // with g_jni held
    if (!o) return o;
    LocalRefs *l = locals();
    if (l->n == l->cap) {
        l->cap = l->cap ? l->cap * 2 : 64;
        l->refs = realloc(l->refs, (size_t)l->cap * sizeof *l->refs);
    }
    l->refs[l->n++] = o;
    o->refs++;
    if (l->n == 4096) LOGW("jni", "4096 local references on one thread: the game may not be releasing them");
    return o;
}

static void local_delete(jobject o) {            // with g_jni held
    LocalRefs *l = locals();
    int floor = l->nmarks ? l->marks[l->nmarks - 1] : 0;
    for (int i = l->n - 1; i >= floor; i--) {
        if (l->refs[i] == o) {
            l->refs[i] = l->refs[--l->n];
            obj_unref(o);
            return;
        }
    }
}

void jni_push_frame(void) {
    lock();
    LocalRefs *l = locals();
    if (l->nmarks < 64) l->marks[l->nmarks++] = l->n;
    else LOGE("jni", "local frames nested too deeply");
    unlock();
}

void jni_pop_frame(void) {
    lock();
    LocalRefs *l = locals();
    int to = l->nmarks ? l->marks[--l->nmarks] : 0;
    while (l->n > to) obj_unref(l->refs[--l->n]);
    unlock();
}

// ---- objects -------------------------------------------------------------------------------------------
static jobject obj_alloc(JKind kind, jobject cls) {
    jobject o = calloc(1, sizeof *o);
    o->magic = OBJ_MAGIC;
    o->kind = kind;
    o->cls = cls;
    return o;
}

static void obj_ref(jobject o) { if (o) o->refs++; }

static void obj_unref(jobject o) {
    if (!o || o->permanent || --o->refs > 0) return;
    if (o->kind == JK_ARRAY && o->elem == 'L')
        for (int i = 0; i < o->count; i++) obj_unref(((jobject *)o->data)[i]);
    for (JFieldVal *f = o->fields, *next; f; f = next) {
        next = f->next;
        if (f->f->sig[0] == 'L' || f->f->sig[0] == '[') obj_unref(f->v.l);
        free(f);
    }
    if (o->payload_free) o->payload_free(o->payload);
    free(o->utf);
    free(o->u16);
    free(o->data);
    o->magic = 0;
    free(o);
}


void jni_obj_set_payload(jobject o, void *payload, void (*free_fn)(void *)) {
    o->payload = payload;
    o->payload_free = free_fn;
}

// ---- classes, methods, fields ------------------------------------------------------------------------------
typedef struct ClassEnt { jobject cls; struct ClassEnt *next; } ClassEnt;
typedef struct IdEnt { void *id; struct IdEnt *next; } IdEnt;   // JMethod* / JField*
#define CLASS_BUCKETS 256
static ClassEnt *g_classes[CLASS_BUCKETS];
static IdEnt *g_methods, *g_fields;
static jobject g_class_class, g_string_class;

static unsigned hash_str(const char *s) {
    unsigned h = 5381;
    while (*s) h = h * 33 + (unsigned char)*s++;
    return h;
}

jclass jni_find_class(const char *name) {
    if (!name) return NULL;
    char norm[256];                               // accept "java.lang.String" and "Ljava/lang/String;" too
    size_t len = strlen(name);
    if (name[0] == 'L' && len > 2 && name[len - 1] == ';') { snprintf(norm, sizeof norm, "%.*s", (int)len - 2, name + 1); }
    else snprintf(norm, sizeof norm, "%s", name);
    for (char *p = norm; *p; p++) if (*p == '.') *p = '/';
    lock();
    unsigned b = hash_str(norm) % CLASS_BUCKETS;
    for (ClassEnt *e = g_classes[b]; e; e = e->next)
        if (!strcmp(e->cls->name, norm)) { unlock(); return e->cls; }
    jobject c = obj_alloc(JK_CLASS, g_class_class);
    c->permanent = true;
    c->name = strdup(norm);
    ClassEnt *e = malloc(sizeof *e);
    e->cls = c;
    e->next = g_classes[b];
    g_classes[b] = e;
    unlock();
    LOGD("jni", "class %s", norm);
    return c;
}

// Parses "(IZLjava/lang/String;[B)V" into argument types and a return type (objects and arrays: L).
static bool parse_sig(const char *sig, char *argt, int max, int *nargs, char *ret) {
    const char *p = sig;
    if (*p++ != '(') return false;
    int n = 0;
    while (*p && *p != ')') {
        char t = *p;
        while (*p == '[') p++;
        if (*p == 'L') { p = strchr(p, ';'); if (!p) return false; }
        p++;
        if (n < max) argt[n] = (t == '[') ? 'L' : t;
        n++;
    }
    if (*p != ')') return false;
    p++;
    *ret = (*p == '[') ? 'L' : *p;
    *nargs = n < max ? n : max;
    return true;
}

static jmethodID method_get(jclass cls, const char *name, const char *sig, bool is_static) {
    if (!cls || !name || !sig) return NULL;
    lock();
    for (IdEnt *e = g_methods; e; e = e->next) {
        jmethodID m = e->id;
        if (m->cls == cls && m->is_static == is_static && !strcmp(m->name, name) && !strcmp(m->sig, sig)) { unlock(); return m; }
    }
    jmethodID m = calloc(1, sizeof *m);
    m->cls = cls;
    m->name = strdup(name);
    m->sig = strdup(sig);
    m->is_static = is_static;
    if (!parse_sig(sig, m->argt, (int)sizeof m->argt, &m->nargs, &m->ret)) {
        LOGW("jni", "bad method signature %s for %s.%s", sig, cls->name, name);
        m->ret = 'V';
    }
    m->fn = java_find_method(cls->name, name, sig);
    IdEnt *e = malloc(sizeof *e);
    e->id = m;
    e->next = g_methods;
    g_methods = e;
    unlock();
    LOGD("jni", "method %s%s.%s%s%s", is_static ? "static " : "", cls->name, name, sig, m->fn ? "" : "  (no answer yet)");
    return m;
}

static jfieldID field_get(jclass cls, const char *name, const char *sig, bool is_static) {
    if (!cls || !name || !sig) return NULL;
    lock();
    for (IdEnt *e = g_fields; e; e = e->next) {
        jfieldID f = e->id;
        if (f->cls == cls && f->is_static == is_static && !strcmp(f->name, name) && !strcmp(f->sig, sig)) { unlock(); return f; }
    }
    jfieldID f = calloc(1, sizeof *f);
    f->cls = cls;
    f->name = strdup(name);
    f->sig = strdup(sig);
    f->is_static = is_static;
    IdEnt *e = malloc(sizeof *e);
    e->id = f;
    e->next = g_fields;
    g_fields = e;
    unlock();
    LOGD("jni", "field %s%s.%s %s", is_static ? "static " : "", cls->name, name, sig);
    return f;
}

// ---- field values ------------------------------------------------------------------------------------------
static jvalue field_read(jobject o, jfieldID f) {
    jvalue v = { .j = 0 };
    if (!o || !f) { LOGW("jni", "field read on a null %s", o ? "field" : "object"); return v; }
    lock();
    for (JFieldVal *fv = o->fields; fv; fv = fv->next)
        if (fv->f == f) { v = fv->v; unlock(); return v; }
    unlock();
    if (java_field_default(o, f, &v)) return v;
    if (!f->warned) {
        f->warned = true;
        LOGW("java", "field %s.%s %s has no value (read as 0)", f->cls->name, f->name, f->sig);
    }
    return v;
}

static void field_write(jobject o, jfieldID f, jvalue v) {
    if (!o || !f) return;
    bool is_obj = f->sig[0] == 'L' || f->sig[0] == '[';
    lock();
    JFieldVal *fv = o->fields;
    while (fv && fv->f != f) fv = fv->next;
    if (!fv) {
        fv = calloc(1, sizeof *fv);
        fv->f = f;
        fv->next = o->fields;
        o->fields = fv;
    } else if (is_obj) {
        obj_unref(fv->v.l);
    }
    if (is_obj) obj_ref(v.l);
    fv->v = v;
    unlock();
}

static jfieldID field_by_name(jobject o, const char *name, const char *sig) {
    jobject cls = o->kind == JK_CLASS ? o : o->cls;
    if (!sig) {                                   // find an existing field of that name, any type
        lock();
        for (IdEnt *e = g_fields; e; e = e->next) {
            jfieldID f = e->id;
            if (f->cls == cls && !strcmp(f->name, name)) { unlock(); return f; }
        }
        unlock();
        return NULL;
    }
    return field_get(cls, name, sig, o->kind == JK_CLASS);
}

void jni_set_field(jobject o, const char *name, const char *sig, jvalue v) { field_write(o, field_by_name(o, name, sig), v); }
void jni_set_field_str(jobject o, const char *name, const char *text) {
    jstring s = jni_new_string(text);
    jni_set_field(o, name, "Ljava/lang/String;", (jvalue){ .l = s });
}
void jni_set_field_int(jobject o, const char *name, jint v) { jni_set_field(o, name, "I", (jvalue){ .i = v }); }
void jni_set_field_bool(jobject o, const char *name, bool v) { jni_set_field(o, name, "Z", (jvalue){ .z = v }); }
void jni_set_field_float(jobject o, const char *name, float v) { jni_set_field(o, name, "F", (jvalue){ .f = v }); }

// ---- strings -----------------------------------------------------------------------------------------------
static jobject string_from_utf8(const char *utf, size_t n) {
    lock();
    jobject s = obj_alloc(JK_STRING, g_string_class);
    s->utf = malloc(n + 1);
    memcpy(s->utf, utf, n);
    s->utf[n] = 0;
    s->len16 = -1;
    local_add(s);
    unlock();
    return s;
}
jstring jni_new_string(const char *utf8) { return utf8 ? string_from_utf8(utf8, strlen(utf8)) : NULL; }
const char *jni_string_utf(jobject s) { return jni_is_ours(s) && s->kind == JK_STRING ? s->utf : NULL; }

// UTF-8 (Java's "modified UTF-8" is accepted too) -> UTF-16, made once per string
static void string_make_u16(jobject s) {
    if (s->u16) return;
    size_t n = strlen(s->utf);
    jchar *out = malloc((n + 1) * sizeof(jchar));
    int k = 0;
    const unsigned char *p = (const unsigned char *)s->utf;
    while (*p) {
        uint32_t c = *p++;
        if (c >= 0xF0 && p[0] && p[1] && p[2]) { c = ((c & 7) << 18) | ((p[0] & 63u) << 12) | ((p[1] & 63u) << 6) | (p[2] & 63u); p += 3; }
        else if (c >= 0xE0 && p[0] && p[1]) { c = ((c & 15) << 12) | ((p[0] & 63u) << 6) | (p[1] & 63u); p += 2; }
        else if (c >= 0xC0 && p[0]) { c = ((c & 31) << 6) | (p[0] & 63u); p += 1; }
        if (c >= 0x10000) { c -= 0x10000; out[k++] = (jchar)(0xD800 + (c >> 10)); out[k++] = (jchar)(0xDC00 + (c & 0x3FF)); }
        else out[k++] = (jchar)c;
    }
    out[k] = 0;
    s->u16 = out;
    s->len16 = k;
}

static size_t utf16_to_utf8(const jchar *in, int n, char *out) {   // out NULL: just count
    size_t k = 0;
    for (int i = 0; i < n; i++) {
        uint32_t c = in[i];
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && in[i + 1] >= 0xDC00 && in[i + 1] < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (in[i + 1] - 0xDC00u);
            i++;
        }
        unsigned char b[4];
        int m;
        if (c < 0x80) { b[0] = (unsigned char)c; m = 1; }
        else if (c < 0x800) { b[0] = (unsigned char)(0xC0 | (c >> 6)); b[1] = (unsigned char)(0x80 | (c & 63)); m = 2; }
        else if (c < 0x10000) { b[0] = (unsigned char)(0xE0 | (c >> 12)); b[1] = (unsigned char)(0x80 | ((c >> 6) & 63)); b[2] = (unsigned char)(0x80 | (c & 63)); m = 3; }
        else { b[0] = (unsigned char)(0xF0 | (c >> 18)); b[1] = (unsigned char)(0x80 | ((c >> 12) & 63)); b[2] = (unsigned char)(0x80 | ((c >> 6) & 63)); b[3] = (unsigned char)(0x80 | (c & 63)); m = 4; }
        if (out) memcpy(out + k, b, (size_t)m);
        k += (size_t)m;
    }
    return k;
}

// ---- arrays ---------------------------------------------------------------------------------------------------
static int elem_size(char t) {
    switch (t) {
    case 'Z': case 'B': return 1;
    case 'C': case 'S': return 2;
    case 'J': case 'D': return 8;
    case 'L': return (int)sizeof(jobject);
    default: return 4;
    }
}

jobject jni_new_array(char elem, int count) {
    if (count < 0) return NULL;
    char cname[4] = {'[', elem == 'L' ? 'L' : elem, 0, 0};
    jobject cls = jni_find_class(elem == 'L' ? "[Ljava/lang/Object;" : cname);
    lock();
    jobject a = obj_alloc(JK_ARRAY, cls);
    a->elem = elem;
    a->count = count;
    a->data = calloc((size_t)(count ? count : 1), (size_t)elem_size(elem));
    local_add(a);
    unlock();
    return a;
}
jobject jni_new_byte_array(const void *data, int count) {
    jobject a = jni_new_array('B', count);
    if (a && data) memcpy(a->data, data, (size_t)count);
    return a;
}

jobject jni_new_object(const char *class_name) {
    jobject cls = jni_find_class(class_name);
    lock();
    jobject o = obj_alloc(JK_OBJECT, cls);
    local_add(o);
    unlock();
    return o;
}

// ---- calls ---------------------------------------------------------------------------------------------------
static jvalue call(jobject self, jmethodID m, const jvalue *args) {
    jvalue r = { .j = 0 };
    if (!m) { LOGE("jni", "call through a null method ID"); return r; }
    if (m->fn) return m->fn(self, args, m);
    if (!m->warned) {
        m->warned = true;
        LOGW("java", "%s.%s%s has no answer yet (returned 0)", m->cls->name, m->name, m->sig);
    }
    return r;
}

static jvalue call_va(jobject self, jmethodID m, va_list ap) {
    jvalue args[24];
    if (!m) return call(self, m, NULL);
    for (int i = 0; i < m->nargs; i++) {
        switch (m->argt[i]) {
        case 'J': args[i].j = va_arg(ap, jlong); break;
        case 'F': args[i].f = (jfloat)va_arg(ap, double); break;
        case 'D': args[i].d = va_arg(ap, double); break;
        case 'L': args[i].l = va_arg(ap, jobject); break;
        default: args[i].j = 0; args[i].i = va_arg(ap, jint); break;
        }
    }
    return call(self, m, args);
}

// ---- the JNIEnv functions -----------------------------------------------------------------------------------------
SFP static jint GetVersion(JNIEnv *e) { return JNI_VERSION_1_6; }
SFP static jclass DefineClass(JNIEnv *e, const char *name, jobject loader, const jbyte *buf, jsize n) { LOGW("jni", "DefineClass(%s) not supported", name); return NULL; }
SFP static jclass FindClass(JNIEnv *e, const char *name) { return jni_find_class(name); }
SFP static jmethodID FromReflectedMethod(JNIEnv *e, jobject m) { LOGW("jni", "FromReflectedMethod not supported"); return NULL; }
SFP static jfieldID FromReflectedField(JNIEnv *e, jobject f) { LOGW("jni", "FromReflectedField not supported"); return NULL; }
SFP static jobject ToReflectedMethod(JNIEnv *e, jclass c, jmethodID m, jboolean st) { LOGW("jni", "ToReflectedMethod not supported"); return NULL; }
SFP static jclass GetSuperclass(JNIEnv *e, jclass c) { return c && strcmp(c->name, "java/lang/Object") ? jni_find_class("java/lang/Object") : NULL; }
SFP static jboolean IsAssignableFrom(JNIEnv *e, jclass a, jclass b) { return 1; }
SFP static jobject ToReflectedField(JNIEnv *e, jclass c, jfieldID f, jboolean st) { LOGW("jni", "ToReflectedField not supported"); return NULL; }
SFP static jint Throw(JNIEnv *e, jthrowable t) { LOGW("jni", "the game threw a Java exception (ignored)"); return 0; }
SFP static jint ThrowNew(JNIEnv *e, jclass c, const char *msg) { LOGW("jni", "the game threw %s: %s (ignored)", c ? c->name : "?", msg ? msg : ""); return 0; }
SFP static jthrowable ExceptionOccurred(JNIEnv *e) { return NULL; }
SFP static void ExceptionDescribe(JNIEnv *e) {}
SFP static void ExceptionClear(JNIEnv *e) {}
SFP static void FatalError(JNIEnv *e, const char *msg) { LOGE("jni", "FatalError: %s", msg ? msg : ""); log_flush(); abort(); }
SFP static jint PushLocalFrame(JNIEnv *e, jint cap) { jni_push_frame(); return 0; }
SFP static jobject PopLocalFrame(JNIEnv *e, jobject result) {
    lock();
    obj_ref(result);                             // keep it alive across the pop...
    unlock();
    jni_pop_frame();
    lock();
    if (result) { local_add(result); obj_unref(result); }   // ...as a local in the outer frame
    unlock();
    return result;
}
SFP static jobject NewGlobalRef(JNIEnv *e, jobject o) { lock(); obj_ref(o); unlock(); return o; }
SFP static void DeleteGlobalRef(JNIEnv *e, jobject o) { lock(); obj_unref(o); unlock(); }
SFP static void DeleteLocalRef(JNIEnv *e, jobject o) { if (!o) return; lock(); local_delete(o); unlock(); }
SFP static jboolean IsSameObject(JNIEnv *e, jobject a, jobject b) { return a == b; }
SFP static jobject NewLocalRef(JNIEnv *e, jobject o) { lock(); local_add(o); unlock(); return o; }
SFP static jint EnsureLocalCapacity(JNIEnv *e, jint n) { return 0; }
SFP static jobject AllocObject(JNIEnv *e, jclass c) { return c ? jni_new_object(c->name) : NULL; }
SFP static jobject NewObjectA(JNIEnv *e, jclass c, jmethodID m, const jvalue *a) {
    jobject o = AllocObject(e, c);
    if (o && m) call(o, m, a);                    // the constructor, if we answer it
    return o;
}
SFP static jobject NewObjectV(JNIEnv *e, jclass c, jmethodID m, va_list ap) {
    jobject o = AllocObject(e, c);
    if (o && m) call_va(o, m, ap);
    return o;
}
SFP static jobject NewObject(JNIEnv *e, jclass c, jmethodID m, ...) {
    va_list ap;
    va_start(ap, m);
    jobject o = NewObjectV(e, c, m, ap);
    va_end(ap);
    return o;
}
SFP static jclass GetObjectClass(JNIEnv *e, jobject o) {
    if (!jni_is_ours(o)) { LOGW("jni", "GetObjectClass on %p, which is not an object", (void *)o); return jni_find_class("java/lang/Object"); }
    return o->kind == JK_CLASS ? g_class_class : o->cls;
}
SFP static jboolean IsInstanceOf(JNIEnv *e, jobject o, jclass c) {
    if (!o) return 1;                             // null is an instance of everything
    if (!c || !strcmp(c->name, "java/lang/Object")) return 1;
    jclass oc = GetObjectClass(e, o);
    return oc == c;
}
SFP static jmethodID GetMethodID(JNIEnv *e, jclass c, const char *name, const char *sig) { return method_get(c, name, sig, false); }

// Call<Type>Method{,V,A}, CallNonvirtual<Type>Method{,V,A}, CallStatic<Type>Method{,V,A}
#define CALLS(Type, ctype, member)                                                                         \
    SFP static ctype Call##Type##MethodV(JNIEnv *e, jobject o, jmethodID m, va_list ap) { return (ctype)call_va(o, m, ap).member; } \
    SFP static ctype Call##Type##MethodA(JNIEnv *e, jobject o, jmethodID m, const jvalue *a) { return (ctype)call(o, m, a).member; } \
    SFP static ctype Call##Type##Method(JNIEnv *e, jobject o, jmethodID m, ...) {                           \
        va_list ap; va_start(ap, m); jvalue r = call_va(o, m, ap); va_end(ap); return (ctype)r.member; }      \
    SFP static ctype CallNonvirtual##Type##MethodV(JNIEnv *e, jobject o, jclass c, jmethodID m, va_list ap) { return (ctype)call_va(o, m, ap).member; } \
    SFP static ctype CallNonvirtual##Type##MethodA(JNIEnv *e, jobject o, jclass c, jmethodID m, const jvalue *a) { return (ctype)call(o, m, a).member; } \
    SFP static ctype CallNonvirtual##Type##Method(JNIEnv *e, jobject o, jclass c, jmethodID m, ...) {        \
        va_list ap; va_start(ap, m); jvalue r = call_va(o, m, ap); va_end(ap); return (ctype)r.member; }      \
    SFP static ctype CallStatic##Type##MethodV(JNIEnv *e, jclass c, jmethodID m, va_list ap) { return (ctype)call_va(c, m, ap).member; } \
    SFP static ctype CallStatic##Type##MethodA(JNIEnv *e, jclass c, jmethodID m, const jvalue *a) { return (ctype)call(c, m, a).member; } \
    SFP static ctype CallStatic##Type##Method(JNIEnv *e, jclass c, jmethodID m, ...) {                      \
        va_list ap; va_start(ap, m); jvalue r = call_va(c, m, ap); va_end(ap); return (ctype)r.member; }

CALLS(Object, jobject, l)
CALLS(Boolean, jboolean, z)
CALLS(Byte, jbyte, b)
CALLS(Char, jchar, c)
CALLS(Short, jshort, s)
CALLS(Int, jint, i)
CALLS(Long, jlong, j)
CALLS(Float, jfloat, f)
CALLS(Double, jdouble, d)

SFP static void CallVoidMethodV(JNIEnv *e, jobject o, jmethodID m, va_list ap) { call_va(o, m, ap); }
SFP static void CallVoidMethodA(JNIEnv *e, jobject o, jmethodID m, const jvalue *a) { call(o, m, a); }
SFP static void CallVoidMethod(JNIEnv *e, jobject o, jmethodID m, ...) { va_list ap; va_start(ap, m); call_va(o, m, ap); va_end(ap); }
SFP static void CallNonvirtualVoidMethodV(JNIEnv *e, jobject o, jclass c, jmethodID m, va_list ap) { call_va(o, m, ap); }
SFP static void CallNonvirtualVoidMethodA(JNIEnv *e, jobject o, jclass c, jmethodID m, const jvalue *a) { call(o, m, a); }
SFP static void CallNonvirtualVoidMethod(JNIEnv *e, jobject o, jclass c, jmethodID m, ...) { va_list ap; va_start(ap, m); call_va(o, m, ap); va_end(ap); }
SFP static void CallStaticVoidMethodV(JNIEnv *e, jclass c, jmethodID m, va_list ap) { call_va(c, m, ap); }
SFP static void CallStaticVoidMethodA(JNIEnv *e, jclass c, jmethodID m, const jvalue *a) { call(c, m, a); }
SFP static void CallStaticVoidMethod(JNIEnv *e, jclass c, jmethodID m, ...) { va_list ap; va_start(ap, m); call_va(c, m, ap); va_end(ap); }

SFP static jfieldID GetFieldID(JNIEnv *e, jclass c, const char *name, const char *sig) { return field_get(c, name, sig, false); }
SFP static jfieldID GetStaticFieldID(JNIEnv *e, jclass c, const char *name, const char *sig) { return field_get(c, name, sig, true); }
SFP static jmethodID GetStaticMethodID(JNIEnv *e, jclass c, const char *name, const char *sig) { return method_get(c, name, sig, true); }

// Get<Type>Field / Set<Type>Field, and the static versions (static fields live on the class object)
#define FIELDS(Type, ctype, member)                                                                         \
    SFP static ctype Get##Type##Field(JNIEnv *e, jobject o, jfieldID f) { return (ctype)field_read(o, f).member; } \
    SFP static void Set##Type##Field(JNIEnv *e, jobject o, jfieldID f, ctype v) { jvalue x = { .j = 0 }; x.member = v; field_write(o, f, x); } \
    SFP static ctype GetStatic##Type##Field(JNIEnv *e, jclass c, jfieldID f) { return (ctype)field_read(c, f).member; } \
    SFP static void SetStatic##Type##Field(JNIEnv *e, jclass c, jfieldID f, ctype v) { jvalue x = { .j = 0 }; x.member = v; field_write(c, f, x); }

FIELDS(Object, jobject, l)
FIELDS(Boolean, jboolean, z)
FIELDS(Byte, jbyte, b)
FIELDS(Char, jchar, c)
FIELDS(Short, jshort, s)
FIELDS(Int, jint, i)
FIELDS(Long, jlong, j)
FIELDS(Float, jfloat, f)
FIELDS(Double, jdouble, d)

SFP static jstring NewString(JNIEnv *e, const jchar *u, jsize n) {
    size_t len = utf16_to_utf8(u, n, NULL);
    char *buf = malloc(len + 1);
    utf16_to_utf8(u, n, buf);
    jstring s = string_from_utf8(buf, len);
    free(buf);
    return s;
}
SFP static jsize GetStringLength(JNIEnv *e, jstring s) {
    if (!jni_string_utf(s)) return 0;
    lock(); string_make_u16(s); unlock();
    return s->len16;
}
SFP static const jchar *GetStringChars(JNIEnv *e, jstring s, jboolean *copy) {
    if (copy) *copy = 0;
    if (!jni_string_utf(s)) return NULL;
    lock(); string_make_u16(s); unlock();
    return s->u16;
}
SFP static void ReleaseStringChars(JNIEnv *e, jstring s, const jchar *c) {}
SFP static jstring NewStringUTF(JNIEnv *e, const char *utf) { return jni_new_string(utf); }
SFP static jsize GetStringUTFLength(JNIEnv *e, jstring s) { const char *u = jni_string_utf(s); return u ? (jsize)strlen(u) : 0; }
SFP static const char *GetStringUTFChars(JNIEnv *e, jstring s, jboolean *copy) {
    if (copy) *copy = 0;
    const char *u = jni_string_utf(s);
    if (!u && s) LOGW("jni", "GetStringUTFChars on %p, which is not a string", (void *)s);
    return u;
}
SFP static void ReleaseStringUTFChars(JNIEnv *e, jstring s, const char *u) {}
SFP static void GetStringRegion(JNIEnv *e, jstring s, jsize start, jsize n, jchar *buf) {
    if (!jni_string_utf(s)) return;
    lock(); string_make_u16(s); unlock();
    if (start < 0 || n < 0 || start + n > s->len16) { LOGW("jni", "GetStringRegion out of range"); return; }
    memcpy(buf, s->u16 + start, (size_t)n * sizeof(jchar));
}
SFP static void GetStringUTFRegion(JNIEnv *e, jstring s, jsize start, jsize n, char *buf) {
    if (!jni_string_utf(s)) return;
    lock(); string_make_u16(s); unlock();
    if (start < 0 || n < 0 || start + n > s->len16) { LOGW("jni", "GetStringUTFRegion out of range"); return; }
    size_t k = utf16_to_utf8(s->u16 + start, n, buf);
    buf[k] = 0;
}
SFP static const jchar *GetStringCritical(JNIEnv *e, jstring s, jboolean *copy) { return GetStringChars(e, s, copy); }
SFP static void ReleaseStringCritical(JNIEnv *e, jstring s, const jchar *c) {}

SFP static jsize GetArrayLength(JNIEnv *e, jarray a) { return jni_is_ours(a) && a->kind == JK_ARRAY ? a->count : 0; }
SFP static jarray NewObjectArray(JNIEnv *e, jsize n, jclass c, jobject init) {
    jarray a = jni_new_array('L', n);
    if (a && init) {
        lock();
        for (int i = 0; i < n; i++) { ((jobject *)a->data)[i] = init; obj_ref(init); }
        unlock();
    }
    return a;
}
SFP static jobject GetObjectArrayElement(JNIEnv *e, jarray a, jsize i) {
    if (!jni_is_ours(a) || a->kind != JK_ARRAY || i < 0 || i >= a->count) { LOGW("jni", "GetObjectArrayElement out of range"); return NULL; }
    lock();
    jobject o = ((jobject *)a->data)[i];
    local_add(o);
    unlock();
    return o;
}
void jni_array_set(jobject a, int i, jobject v) {
    if (!jni_is_ours(a) || a->kind != JK_ARRAY || a->elem != 'L' || i < 0 || i >= a->count) {
        LOGW("jni", "object array element %d out of range", i);
        return;
    }
    lock();
    jobject *slot = &((jobject *)a->data)[i];
    obj_ref(v);                                  // the array holds its own reference
    obj_unref(*slot);
    *slot = v;
    unlock();
}
SFP static void SetObjectArrayElement(JNIEnv *e, jarray a, jsize i, jobject v) { jni_array_set(a, i, v); }

// New<Type>Array, Get/Release<Type>ArrayElements, Get/Set<Type>ArrayRegion
#define ARRAYS(Type, ctype, t)                                                                              \
    SFP static jarray New##Type##Array(JNIEnv *e, jsize n) { return jni_new_array(t, n); }                  \
    SFP static ctype *Get##Type##ArrayElements(JNIEnv *e, jarray a, jboolean *copy) {                        \
        if (copy) { *copy = 0; }                                                                            \
        return jni_is_ours(a) && a->kind == JK_ARRAY ? (ctype *)a->data : NULL; }                           \
    SFP static void Release##Type##ArrayElements(JNIEnv *e, jarray a, ctype *p, jint mode) {}               \
    SFP static void Get##Type##ArrayRegion(JNIEnv *e, jarray a, jsize start, jsize n, ctype *buf) {          \
        if (!jni_is_ours(a) || start < 0 || n < 0 || start + n > a->count) { LOGW("jni", "Get" #Type "ArrayRegion out of range"); return; } \
        memcpy(buf, (ctype *)a->data + start, (size_t)n * sizeof(ctype)); }                                 \
    SFP static void Set##Type##ArrayRegion(JNIEnv *e, jarray a, jsize start, jsize n, const ctype *buf) {    \
        if (!jni_is_ours(a) || start < 0 || n < 0 || start + n > a->count) { LOGW("jni", "Set" #Type "ArrayRegion out of range"); return; } \
        memcpy((ctype *)a->data + start, buf, (size_t)n * sizeof(ctype)); }

ARRAYS(Boolean, jboolean, 'Z')
ARRAYS(Byte, jbyte, 'B')
ARRAYS(Char, jchar, 'C')
ARRAYS(Short, jshort, 'S')
ARRAYS(Int, jint, 'I')
ARRAYS(Long, jlong, 'J')
ARRAYS(Float, jfloat, 'F')
ARRAYS(Double, jdouble, 'D')

SFP static void *GetPrimitiveArrayCritical(JNIEnv *e, jarray a, jboolean *copy) { if (copy) *copy = 0; return jni_is_ours(a) ? a->data : NULL; }
SFP static void ReleasePrimitiveArrayCritical(JNIEnv *e, jarray a, void *p, jint mode) {}

extern void jni_register_native(const char *cls, const char *name, const char *sig, void *fn);
SFP static jint RegisterNatives(JNIEnv *e, jclass c, const JNINativeMethod *m, jint n) {
    for (jint i = 0; i < n; i++) jni_register_native(c->name, m[i].name, m[i].signature, m[i].fnPtr);
    LOGI("jni", "%s: %d native methods registered", c->name, (int)n);
    return 0;
}
SFP static jint UnregisterNatives(JNIEnv *e, jclass c) { return 0; }
SFP static jint MonitorEnter(JNIEnv *e, jobject o) { return 0; }
SFP static jint MonitorExit(JNIEnv *e, jobject o) { return 0; }
SFP static jint GetJavaVM(JNIEnv *e, JavaVM **vm) { *vm = jni_vm(); return 0; }
SFP static jweak NewWeakGlobalRef(JNIEnv *e, jobject o) { return NewGlobalRef(e, o); }
SFP static void DeleteWeakGlobalRef(JNIEnv *e, jweak o) { DeleteGlobalRef(e, o); }
SFP static jboolean ExceptionCheck(JNIEnv *e) { return 0; }
SFP static jobject NewDirectByteBuffer(JNIEnv *e, void *addr, jlong cap) {
    jobject o = jni_new_object("java/nio/DirectByteBuffer");
    o->payload = addr;
    o->count = (int)cap;
    return o;
}
SFP static void *GetDirectBufferAddress(JNIEnv *e, jobject o) { return jni_is_ours(o) ? o->payload : NULL; }
SFP static jlong GetDirectBufferCapacity(JNIEnv *e, jobject o) { return jni_is_ours(o) ? o->count : -1; }
SFP static jint GetObjectRefType(JNIEnv *e, jobject o) { return 1; }

// ---- the JavaVM functions ----------------------------------------------------------------------------------------
// There is one environment for every thread (nothing in it is per-thread; local references are).
SFP static jint DestroyJavaVM(JavaVM *vm) { return 0; }
SFP static jint AttachCurrentThread(JavaVM *vm, JNIEnv **env, void *args) { *env = jni_env(); return JNI_OK; }
SFP static jint DetachCurrentThread(JavaVM *vm) {
    lock();
    LocalRefs *l = pthread_getspecific(g_local_key);
    if (l) {
        while (l->n > 0) obj_unref(l->refs[--l->n]);
        l->nmarks = 0;
    }
    unlock();
    return JNI_OK;
}
SFP static jint GetEnv(JavaVM *vm, void **env, jint version) { *env = jni_env(); return JNI_OK; }

// ---- tables ---------------------------------------------------------------------------------------------------------
static void *g_env_fns[233];
static const void *g_env_table = g_env_fns;
static void *g_vm_fns[8];
static const void *g_vm_table = g_vm_fns;

JNIEnv *jni_env(void) { return (JNIEnv *)&g_env_table; }
JavaVM *jni_vm(void) { return (JavaVM *)&g_vm_table; }

SFP static void unused_slot(void) { LOGE("jni", "the game called a reserved JNI slot"); }

void jni_init(void) {
    pthread_mutexattr_t a;
    pthread_mutexattr_init(&a);
    pthread_mutexattr_settype(&a, PTHREAD_MUTEX_RECURSIVE);
    pthread_mutex_init(&g_jni, &a);
    pthread_mutexattr_destroy(&a);
    pthread_key_create(&g_local_key, NULL);
    g_class_class = jni_find_class("java/lang/Class");
    g_string_class = jni_find_class("java/lang/String");

    void **t = g_env_fns;
    for (int i = 0; i < 233; i++) t[i] = (void *)unused_slot;
    int i = 4;
#define F(fn) t[i++] = (void *)(fn)
    F(GetVersion); F(DefineClass); F(FindClass); F(FromReflectedMethod); F(FromReflectedField);
    F(ToReflectedMethod); F(GetSuperclass); F(IsAssignableFrom); F(ToReflectedField); F(Throw); F(ThrowNew);
    F(ExceptionOccurred); F(ExceptionDescribe); F(ExceptionClear); F(FatalError); F(PushLocalFrame);
    F(PopLocalFrame); F(NewGlobalRef); F(DeleteGlobalRef); F(DeleteLocalRef); F(IsSameObject); F(NewLocalRef);
    F(EnsureLocalCapacity); F(AllocObject); F(NewObject); F(NewObjectV); F(NewObjectA); F(GetObjectClass);
    F(IsInstanceOf); F(GetMethodID);
#define F3(prefix, Type) F(prefix##Type##Method); F(prefix##Type##MethodV); F(prefix##Type##MethodA)
#define ALL_TYPES(prefix) F3(prefix, Object); F3(prefix, Boolean); F3(prefix, Byte); F3(prefix, Char); F3(prefix, Short); \
    F3(prefix, Int); F3(prefix, Long); F3(prefix, Float); F3(prefix, Double); F3(prefix, Void)
    ALL_TYPES(Call);                                          // 34..63
    ALL_TYPES(CallNonvirtual);                                // 64..93
    F(GetFieldID);                                            // 94
    F(GetObjectField); F(GetBooleanField); F(GetByteField); F(GetCharField); F(GetShortField); F(GetIntField);
    F(GetLongField); F(GetFloatField); F(GetDoubleField);
    F(SetObjectField); F(SetBooleanField); F(SetByteField); F(SetCharField); F(SetShortField); F(SetIntField);
    F(SetLongField); F(SetFloatField); F(SetDoubleField);
    F(GetStaticMethodID);                                     // 113
    ALL_TYPES(CallStatic);                                    // 114..143
    F(GetStaticFieldID);                                      // 144
    F(GetStaticObjectField); F(GetStaticBooleanField); F(GetStaticByteField); F(GetStaticCharField);
    F(GetStaticShortField); F(GetStaticIntField); F(GetStaticLongField); F(GetStaticFloatField); F(GetStaticDoubleField);
    F(SetStaticObjectField); F(SetStaticBooleanField); F(SetStaticByteField); F(SetStaticCharField);
    F(SetStaticShortField); F(SetStaticIntField); F(SetStaticLongField); F(SetStaticFloatField); F(SetStaticDoubleField);
    F(NewString); F(GetStringLength); F(GetStringChars); F(ReleaseStringChars);           // 163..166
    F(NewStringUTF); F(GetStringUTFLength); F(GetStringUTFChars); F(ReleaseStringUTFChars); // 167..170
    F(GetArrayLength); F(NewObjectArray); F(GetObjectArrayElement); F(SetObjectArrayElement);
    F(NewBooleanArray); F(NewByteArray); F(NewCharArray); F(NewShortArray); F(NewIntArray); F(NewLongArray);
    F(NewFloatArray); F(NewDoubleArray);
    F(GetBooleanArrayElements); F(GetByteArrayElements); F(GetCharArrayElements); F(GetShortArrayElements);
    F(GetIntArrayElements); F(GetLongArrayElements); F(GetFloatArrayElements); F(GetDoubleArrayElements);
    F(ReleaseBooleanArrayElements); F(ReleaseByteArrayElements); F(ReleaseCharArrayElements);
    F(ReleaseShortArrayElements); F(ReleaseIntArrayElements); F(ReleaseLongArrayElements);
    F(ReleaseFloatArrayElements); F(ReleaseDoubleArrayElements);
    F(GetBooleanArrayRegion); F(GetByteArrayRegion); F(GetCharArrayRegion); F(GetShortArrayRegion);
    F(GetIntArrayRegion); F(GetLongArrayRegion); F(GetFloatArrayRegion); F(GetDoubleArrayRegion);
    F(SetBooleanArrayRegion); F(SetByteArrayRegion); F(SetCharArrayRegion); F(SetShortArrayRegion);
    F(SetIntArrayRegion); F(SetLongArrayRegion); F(SetFloatArrayRegion); F(SetDoubleArrayRegion);
    F(RegisterNatives); F(UnregisterNatives); F(MonitorEnter); F(MonitorExit); F(GetJavaVM);   // 215..219
    F(GetStringRegion); F(GetStringUTFRegion); F(GetPrimitiveArrayCritical); F(ReleasePrimitiveArrayCritical);
    F(GetStringCritical); F(ReleaseStringCritical); F(NewWeakGlobalRef); F(DeleteWeakGlobalRef);
    F(ExceptionCheck); F(NewDirectByteBuffer); F(GetDirectBufferAddress); F(GetDirectBufferCapacity);
    F(GetObjectRefType);
#undef F3
#undef ALL_TYPES
    if (i != 233) LOGE("jni", "JNIEnv table has %d entries, expected 233", i);
#undef F
    g_vm_fns[0] = g_vm_fns[1] = g_vm_fns[2] = (void *)unused_slot;
    g_vm_fns[3] = (void *)DestroyJavaVM;
    g_vm_fns[4] = (void *)AttachCurrentThread;
    g_vm_fns[5] = (void *)DetachCurrentThread;
    g_vm_fns[6] = (void *)GetEnv;
    g_vm_fns[7] = (void *)AttachCurrentThread;   // AttachCurrentThreadAsDaemon
    java_init();
    LOGI("jni", "Java side ready");
}
