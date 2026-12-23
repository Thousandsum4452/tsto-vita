// EA's Nimble SDK on the Java side (com/ea/nimble/...): answered as the Vita's logs show what the game asks.
// Anything not answered here is logged by jni_env.c ("has no answer yet").
//
//   - The log: the game writes through Nimble's ILog (Log.getComponent, getThresholdLevel, writeWithTitle,
//     seen in every log since 0.1.2). Its lines now go to our log under [nimble].
//   - The player id map (from Untapped, MIT, androidrecomp/runtime/jni_env.cpp "PlayerIdObject"): Nimble keeps
//     the account ids a login produces (setPlayerId(key, value)) and the game reads them back with
//     getPlayerIdMap(), walking the java.util.Map with entrySet / iterator / hasNext / next / getKey /
//     getValue. Unanswered, the map is empty and the game's Mayhem id request stops ("Error Blank Mayhem Id").
//   - The synergy id (Untapped): getCurrentSynergyId is the telemetry id the game itself stored in its
//     preferences ("telemetryId"); unanswered, its loading tasks wait for it.
//   - Nimble's environment and network (Untapped's jni_env.cpp, 0.1.9 here): Nimble's C++ half is a proxy
//     over Java components. Asked whether its service directory is there (isDataAvailable), where each service
//     lives (getServerUrlWithKey), the network's state (getStatus, a Java enum read with ordinal()) and the
//     proxy (getHttpProxy), a Java side that answers nothing leaves its Nexus (login) service at status
//     Unknown, which the game shows as "Cannot Connect" without a single request being made. Every service is
//     answered by the built-in server (http://nimble.tsto.local).
//   - Nimble's callbacks (Untapped): Nimble asks Java to do something and waits for Java to call back
//     BaseNativeCallback.nativeCallback(id, result). The anonymous login asks for a Google SafetyNet
//     attestation that way; with no answer it never goes on. It gets the answer a phone without Play
//     Services gives: an empty attestation and no error.
//   - Nimble's persistence and settings: getPersistenceForNimbleComponent gives a store whose setValue /
//     getValue use the preferences (prefs.txt), read back also by getParameter / getStringValue (as in
//     Untapped). Enum constants (static fields of their own class, Persistence$Storage.DOCUMENT) are objects.
#include "java_side.h"
#include "../android/bionic.h"
#include "../core/log.h"
#include <stdint.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ARGS jobject self, const jvalue *a, struct JMethod *m
static jvalue V_INT(jint i) { jvalue v = { .j = 0 }; v.i = i; return v; }
static jvalue V_BOOL(bool b) { jvalue v = { .j = 0 }; v.z = b; return v; }
static jvalue V_OBJ(jobject o) { jvalue v = { .j = 0 }; v.l = o; return v; }
static const char *str_arg(const jvalue *a, struct JMethod *m, int i) {
    return i < m->nargs && m->argt[i] == 'L' ? jni_string_utf(a[i].l) : NULL;
}

// ---- the log ---------------------------------------------------------------------------------------------
static jobject g_ilog;
static jvalue n_log_component(ARGS) {
    (void)self; (void)a; (void)m;
    if (!g_ilog) { g_ilog = jni_new_object("com/ea/nimble/ILog"); g_ilog->permanent = true; }
    return V_OBJ(g_ilog);
}
static jvalue n_log_threshold(ARGS) { (void)self; (void)a; (void)m; return V_INT(0); }   // everything

// write*(level, title, format, Object[] args) and the like: the strings, and the strings in an Object[]
static jvalue n_log_write(ARGS) {
    (void)self;
    char line[900] = "";
    size_t n = 0;
    for (int i = 0; i < m->nargs && n < sizeof line - 2; i++) {
        if (m->argt[i] != 'L') continue;
        jobject o = a[i].l;
        const char *s = jni_string_utf(o);
        if (s) { n += (size_t)snprintf(line + n, sizeof line - n, "%s%s", n ? " | " : "", s); continue; }
        if (jni_is_ours(o) && o->kind == JK_ARRAY && o->elem == 'L') {
            jobject *items = o->data;
            for (int k = 0; k < o->count && n < sizeof line - 2; k++) {
                const char *t = jni_string_utf(items[k]);
                if (t) n += (size_t)snprintf(line + n, sizeof line - n, "%s%s", n ? " | " : "", t);
            }
        }
    }
    if (n > sizeof line - 1) n = sizeof line - 1;
    line[n] = 0;
    int level = m->nargs > 0 && m->argt[0] == 'I' ? a[0].i : 0;
    LOGI("nimble", "(%d) %s", level, line);
    return V_INT(0);
}

// ---- the player id map -------------------------------------------------------------------------------------
typedef struct { char *key, *value; } Pair;
static pthread_mutex_t g_ids_lock = PTHREAD_MUTEX_INITIALIZER;
static Pair *g_ids;
static int g_nids;

typedef enum { PM_MAP = 1, PM_ENTRIES, PM_ITER, PM_ENTRY } PmKind;
typedef struct { PmKind kind; Pair *items; int n; int index; int *refs; } PmObj;   // items shared by a snapshot

static void pm_free(void *p) {
    PmObj *o = p;
    if (--*o->refs == 0) {
        for (int i = 0; i < o->n; i++) { free(o->items[i].key); free(o->items[i].value); }
        free(o->items);
        free(o->refs);
    }
    free(o);
}

static jobject pm_new(const char *cls, PmKind kind, Pair *items, int n, int index, int *refs) {
    jobject j = jni_new_object(cls);
    PmObj *o = calloc(1, sizeof *o);
    *o = (PmObj){ kind, items, n, index, refs };
    (*refs)++;
    jni_obj_set_payload(j, o, pm_free);
    return j;
}

static PmObj *pm_of(jobject self, PmKind kind) {
    if (!jni_is_ours(self) || self->payload_free != pm_free) return NULL;
    PmObj *o = self->payload;
    return o->kind == kind ? o : NULL;
}

static jvalue n_set_player_id(ARGS) {
    (void)self;
    const char *k = str_arg(a, m, 0), *v = str_arg(a, m, 1);
    if (!k) return V_INT(0);
    pthread_mutex_lock(&g_ids_lock);
    int i = 0;
    while (i < g_nids && strcmp(g_ids[i].key, k)) i++;
    if (i == g_nids) {
        Pair *p = realloc(g_ids, (size_t)(g_nids + 1) * sizeof *p);
        if (!p) { pthread_mutex_unlock(&g_ids_lock); return V_INT(0); }
        g_ids = p;
        g_ids[g_nids++] = (Pair){ strdup(k), strdup(v ? v : "") };
    } else {
        free(g_ids[i].value);
        g_ids[i].value = strdup(v ? v : "");
    }
    pthread_mutex_unlock(&g_ids_lock);
    LOGI("nimble", "player id stored: %s (%zu characters)", k, v ? strlen(v) : 0);
    return V_INT(0);
}

static jvalue n_get_player_id_map(ARGS) {
    (void)self; (void)a; (void)m;
    pthread_mutex_lock(&g_ids_lock);
    Pair *copy = calloc((size_t)(g_nids ? g_nids : 1), sizeof *copy);
    for (int i = 0; i < g_nids; i++) copy[i] = (Pair){ strdup(g_ids[i].key), strdup(g_ids[i].value) };
    int n = g_nids;
    pthread_mutex_unlock(&g_ids_lock);
    int *refs = calloc(1, sizeof *refs);
    LOGI("nimble", "player id map asked: %d entries", n);
    return V_OBJ(pm_new("java/util/HashMap", PM_MAP, copy, n, 0, refs));
}

static jvalue n_entry_set(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_MAP);
    return V_OBJ(o ? pm_new("java/util/Set", PM_ENTRIES, o->items, o->n, 0, o->refs) : NULL);
}
static jvalue n_iterator(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_ENTRIES);
    return V_OBJ(o ? pm_new("java/util/Iterator", PM_ITER, o->items, o->n, 0, o->refs) : NULL);
}
static jvalue n_has_next(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_ITER);
    return V_BOOL(o && o->index < o->n);
}
static jvalue n_next(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_ITER);
    if (!o || o->index >= o->n) return V_OBJ(NULL);
    int at = o->index++;
    return V_OBJ(pm_new("java/util/Map$Entry", PM_ENTRY, o->items, o->n, at, o->refs));
}
static jvalue n_entry_key(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_ENTRY);
    return V_OBJ(o ? jni_new_string(o->items[o->index].key) : NULL);
}
static jvalue n_entry_value(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_ENTRY);
    return V_OBJ(o ? jni_new_string(o->items[o->index].value) : NULL);
}
static jvalue n_map_size(ARGS) {
    (void)a; (void)m;
    PmObj *o = pm_of(self, PM_MAP);
    return V_INT(o ? o->n : 0);
}
static bool value_text(jobject v, char *out, size_t n);
static jvalue n_map_get(ARGS) {
    PmObj *o = pm_of(self, PM_MAP);
    char k[256];
    if (!o || m->nargs < 1 || !value_text(a[0].l, k, sizeof k)) return V_OBJ(NULL);
    for (int i = 0; i < o->n; i++)
        if (!strcmp(o->items[i].key, k)) return V_OBJ(jni_new_string(o->items[i].value));
    return V_OBJ(NULL);
}
static jvalue n_map_contains(ARGS) {
    PmObj *o = pm_of(self, PM_MAP);
    char k[256];
    if (!o || m->nargs < 1 || !value_text(a[0].l, k, sizeof k)) return V_BOOL(false);
    for (int i = 0; i < o->n; i++)
        if (!strcmp(o->items[i].key, k)) return V_BOOL(true);
    return V_BOOL(false);
}

// new HashMap(): an empty map of ours (keys and values kept as text)
static jvalue n_map_new(ARGS) {
    (void)a; (void)m;
    PmObj *o = calloc(1, sizeof *o);
    o->kind = PM_MAP;
    o->items = calloc(1, sizeof *o->items);
    o->refs = calloc(1, sizeof *o->refs);
    *o->refs = 1;
    jni_obj_set_payload(self, o, pm_free);
    return V_INT(0);
}

// put(key, value): kept as text; the previous value is not returned (Nimble's C++ ignores it)
static jvalue n_map_put(ARGS) {
    PmObj *o = pm_of(self, PM_MAP);
    char k[256], v[1024];
    if (!o || m->nargs < 2 || !value_text(a[0].l, k, sizeof k)) return V_OBJ(NULL);
    if (!value_text(a[1].l, v, sizeof v)) v[0] = 0;
    for (int i = 0; i < o->n; i++)
        if (!strcmp(o->items[i].key, k)) { free(o->items[i].value); o->items[i].value = strdup(v); return V_OBJ(NULL); }
    Pair *p = realloc(o->items, (size_t)(o->n + 1) * sizeof *p);
    if (!p) return V_OBJ(NULL);
    o->items = p;
    o->items[o->n++] = (Pair){ strdup(k), strdup(v) };
    return V_OBJ(NULL);
}

// ---- ids --------------------------------------------------------------------------------------------------
static jvalue n_synergy_id(ARGS) {
    (void)self; (void)a; (void)m;
    const char *v = java_pref_get("telemetryId");
    return V_OBJ(v ? jni_new_string(v) : NULL);
}


// ---- enum constants ----------------------------------------------------------------------------------------------
// A Java enum constant is an object; the game asks its ordinal() for the number.
typedef struct { int ordinal; } EnumObj;
static void enum_free(void *p) { free(p); }

static jobject enum_new(const char *cls, int ordinal) {
    jobject o = jni_new_object(cls);
    EnumObj *e = calloc(1, sizeof *e);
    e->ordinal = ordinal;
    jni_obj_set_payload(o, e, enum_free);
    o->permanent = true;
    return o;
}

static jvalue n_ordinal(ARGS) {
    (void)a; (void)m;
    if (!jni_is_ours(self) || self->payload_free != enum_free) return V_INT(0);
    return V_INT(((EnumObj *)self->payload)->ordinal);
}

// The class a method returns ("()Lcom/ea/nimble/Network$Status;" -> "com/ea/nimble/Network$Status")
static void return_class(const struct JMethod *m, char *out, size_t n) {
    const char *r = m->sig ? strchr(m->sig, ')') : NULL;
    if (r && r[1] == 'L') {
        snprintf(out, n, "%s", r + 2);
        char *semi = strchr(out, ';');
        if (semi) *semi = 0;
    } else {
        snprintf(out, n, "java/lang/Object");
    }
}

// Nimble's network state: 3 is "reachable over Wi-Fi" (Untapped)
static jvalue n_net_status(ARGS) {
    (void)self; (void)a;
    static jobject status;
    if (!status) {
        char cls[160];
        return_class(m, cls, sizeof cls);
        status = enum_new(cls, 3);
    }
    return V_OBJ(status);
}

// ---- Nimble's environment ----------------------------------------------------------------------------------------
#define NIMBLE_SERVER "http://nimble.tsto.local"

static jvalue n_server_url(ARGS) {
    (void)self;
    const char *key = str_arg(a, m, 0);
    static char seen[1024];                      // each key logged once: they say which services Nimble wants
    if (key && strlen(seen) + strlen(key) + 3 < sizeof seen && !strstr(seen, key)) {
        snprintf(seen + strlen(seen), sizeof seen - strlen(seen), "|%s|", key);
        LOGI("nimble", "service \"%s\" -> %s", key, NIMBLE_SERVER);
    }
    return V_OBJ(jni_new_string(NIMBLE_SERVER));
}

// The app's login client as Nimble's Synergy environment names it. EA's real values are not needed: the
// built-in server answers the login, and these only have to be there (with none, Nexus never starts).
static jvalue n_client_id(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string("tsto-vita-client")); }
static jvalue n_client_secret(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string("tsto-vita-secret")); }

static jvalue n_true(ARGS) { (void)self; (void)a; (void)m; return V_BOOL(true); }
static jvalue n_false(ARGS) { (void)self; (void)a; (void)m; return V_BOOL(false); }
static jvalue n_empty(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string("")); }
static jvalue n_json_empty(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string("{}")); }
static jvalue n_nothing(ARGS) { (void)self; (void)a; (void)m; return V_INT(0); }
static jvalue n_hour(ARGS) { (void)self; (void)a; (void)m; return V_INT(3600); }

// Settings and stored values read by key (Nimble's environment and its persistence share the answer)
static jvalue n_value_by_key(ARGS) {
    (void)self;
    const char *key = str_arg(a, m, 0);
    const char *v = key ? java_pref_get(key) : NULL;
    return V_OBJ(v ? jni_new_string(v) : NULL);
}

// ---- Java's boxed numbers (Long.valueOf(5) and the like) -------------------------------------------------------
typedef struct { char type; jvalue v; } BoxObj;
static void box_free(void *p) { free(p); }

// Integer.valueOf(int), Long.valueOf(long), Boolean.valueOf(boolean), Float/Double.valueOf
static jvalue n_box(ARGS) {
    (void)self;
    if (m->nargs < 1 || m->argt[0] == 'L') return V_OBJ(NULL);     // valueOf(String): not asked so far
    jobject o = jni_new_object(m->cls && m->cls->name ? m->cls->name : "java/lang/Number");
    BoxObj *b = calloc(1, sizeof *b);
    b->type = m->argt[0];
    b->v = a[0];
    jni_obj_set_payload(o, b, box_free);
    return V_OBJ(o);
}

static BoxObj *box_of(jobject o) { return jni_is_ours(o) && o->payload_free == box_free ? o->payload : NULL; }

static double box_double(const BoxObj *b) {
    switch (b->type) {
    case 'J': return (double)b->v.j;
    case 'F': return b->v.f;
    case 'D': return b->v.d;
    case 'Z': return b->v.z ? 1 : 0;
    default: return b->v.i;
    }
}

// intValue / longValue / booleanValue / floatValue / doubleValue: the method's return type says which
static jvalue n_unbox(ARGS) {
    (void)a;
    BoxObj *b = box_of(self);
    jvalue r = { .j = 0 };
    if (!b) return r;
    double d = box_double(b);
    switch (m->ret) {
    case 'J': r.j = b->type == 'J' ? b->v.j : (jlong)d; break;
    case 'F': r.f = (float)d; break;
    case 'D': r.d = d; break;
    case 'Z': r.z = d != 0; break;
    default: r.i = b->type == 'J' ? (jint)b->v.j : (jint)d; break;
    }
    return r;
}

// The text of a value Java would store: a string, an enum's number or a boxed number, else nothing
static bool value_text(jobject v, char *out, size_t n) {
    const char *s = jni_string_utf(v);
    if (s) { snprintf(out, n, "%s", s); return true; }
    if (jni_is_ours(v) && v->payload_free == enum_free) { snprintf(out, n, "%d", ((EnumObj *)v->payload)->ordinal); return true; }
    BoxObj *b = box_of(v);
    if (b) {
        switch (b->type) {
        case 'J': snprintf(out, n, "%lld", (long long)b->v.j); break;
        case 'Z': snprintf(out, n, "%s", b->v.z ? "true" : "false"); break;
        case 'F': case 'D': snprintf(out, n, "%g", box_double(b)); break;
        default: snprintf(out, n, "%d", (int)b->v.i); break;
        }
        return true;
    }
    return false;
}

// toString() of a boxed number
static jvalue n_box_text(ARGS) {
    (void)a; (void)m;
    char t[64];
    return V_OBJ(value_text(self, t, sizeof t) ? jni_new_string(t) : NULL);
}

static jvalue n_set_value(ARGS) {
    (void)self;
    const char *key = str_arg(a, m, 0);
    char text[512];
    if (key && m->nargs > 1 && value_text(a[1].l, text, sizeof text)) {
        java_pref_set(key, text);
        LOGD("nimble", "stored %s", key);
    } else if (key) {
        LOGI("nimble", "stored %s: a value of a kind not kept (%s)", key, m->sig);
    }
    return V_INT(0);
}

// getPersistenceForNimbleComponent(component, storage): one store object per component
static jvalue n_persistence(ARGS) {
    (void)self;
    const char *comp = str_arg(a, m, 0);
    static struct { char name[96]; jobject o; } stores[16];
    static int nstores;
    for (int i = 0; i < nstores; i++)
        if (!strcmp(stores[i].name, comp ? comp : "")) return V_OBJ(stores[i].o);
    char cls[160];
    return_class(m, cls, sizeof cls);
    jobject o = jni_new_object(cls);
    o->permanent = true;
    if (nstores < 16) {
        snprintf(stores[nstores].name, sizeof stores[0].name, "%s", comp ? comp : "");
        stores[nstores++].o = o;
    }
    LOGI("nimble", "storage for %s", comp ? comp : "(none)");
    return V_OBJ(o);
}

// X.getComponent(): Nimble's Java components (SynergyEnvironment, Network, ApplicationEnvironment and the
// rest) are singletons; one object per class the method returns. Their methods are answered by name above
// and below, whichever object they are called on.
static jvalue n_component(ARGS) {
    (void)self; (void)a;
    static struct { char cls[128]; jobject o; } comps[24];
    static int ncomps;
    char cls[128];
    return_class(m, cls, sizeof cls);
    for (int i = 0; i < ncomps; i++)
        if (!strcmp(comps[i].cls, cls)) return V_OBJ(comps[i].o);
    jobject o = jni_new_object(cls);
    o->permanent = true;
    if (ncomps < 24) {
        snprintf(comps[ncomps].cls, sizeof comps[0].cls, "%s", cls);
        comps[ncomps++].o = o;
    }
    return V_OBJ(o);
}

// The app's folders as Android names them (bionic_path() puts them under the data folder)
static jvalue n_cache_path(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string("/data/data/" BIONIC_PACKAGE "/cache")); }
static jvalue n_files_path(ARGS) { (void)self; (void)a; (void)m; return V_OBJ(jni_new_string(BIONIC_FILES_DIR)); }

// getComponentId(component): which component an object Nimble handed out is (its text, as in Untapped)
static jvalue n_component_id(ARGS) {
    (void)self;
    for (int i = 0; i < m->nargs; i++) {
        if (m->argt[i] != 'L') continue;
        const char *s = jni_string_utf(a[i].l);
        if (s) return V_OBJ(jni_new_string(s));
        if (jni_is_ours(a[i].l) && a[i].l->cls) return V_OBJ(jni_new_string(a[i].l->cls->name));
    }
    return V_OBJ(jni_new_string(""));
}

// ---- Nimble's C++ components ----------------------------------------------------------------------------------
// While its constructors run, the game's C++ half registers each of its Nimble components (the Nexus login,
// tracking and others) with Java by name. On Android, Java then runs each one's lifecycle through natives on
// NimbleCppComponentRegistrar$NimbleCppComponent: setup and restore at start, suspend and resume around a
// pause. Each native asks Java which component it was called on (getComponentId, answered above), so the object
// handed to it is the component's name. Without restore() the Nexus service never starts: it waits for it to
// learn that the network and the Synergy environment are there, and the game shows "Cannot connect".
#define COMPONENT_CLASS "com/ea/nimble/bridge/NimbleCppComponentRegistrar$NimbleCppComponent"
#define MAX_COMPONENTS 24
static char g_components[MAX_COMPONENTS][96];
static int g_ncomponents;

static jvalue n_register_component(ARGS) {
    (void)self;
    const char *id = str_arg(a, m, 0);
    if (!id) return V_INT(0);
    for (int i = 0; i < g_ncomponents; i++)
        if (!strcmp(g_components[i], id)) return V_INT(0);
    if (g_ncomponents < MAX_COMPONENTS) snprintf(g_components[g_ncomponents++], sizeof g_components[0], "%s", id);
    LOGI("nimble", "component %s registered", id);
    return V_INT(0);
}

void java_nimble_lifecycle(const char *step) {
    for (int i = 0; i < g_ncomponents; i++) {
        jni_push_frame();
        jobject me = jni_new_string(g_components[i]);
        bool ok = jni_call_method(me, COMPONENT_CLASS, step, "()V", NULL);
        jni_pop_frame();
        LOGD("nimble", "%s %s%s", step, g_components[i], ok ? "" : ": the game has no such step");
    }
    LOGI("nimble", "%s: %d components", step, g_ncomponents);
}

// ---- Nimble's callbacks ----------------------------------------------------------------------------------------
#define CALLBACK_CLASS "com/ea/nimble/bridge/BaseNativeCallback"
typedef struct { jlong id; char type; } CbObj;
static void cb_free(void *p) { free(p); }

// new BaseNativeCallback(id): the id Nimble will look up when the answer comes
static jvalue n_callback_new(ARGS) {
    CbObj *c = calloc(1, sizeof *c);
    c->type = m->nargs > 0 ? m->argt[0] : 'I';
    c->id = m->nargs > 0 ? (c->type == 'J' ? a[0].j : (jlong)a[0].i) : -1;
    jni_obj_set_payload(self, c, cb_free);
    LOGD("nimble", "callback %lld (%s)", (long long)c->id, m->sig);
    return V_INT(0);
}

static CbObj *callback_of(jobject o) {
    return jni_is_ours(o) && o->payload_free == cb_free ? o->payload : NULL;
}

// Calls the game's BaseNativeCallback.nativeCallback(id, Object[] {value, error}) now, on this thread (as
// Untapped does by default: the answer arrives before the request returns).
static bool deliver(jobject cb, const char *value, const char *what) {
    CbObj *c = callback_of(cb);
    if (!c) return false;
    jni_push_frame();                            // the array and its texts are released when the call returns
    jobject arr = jni_new_array('L', 2);
    jni_array_set(arr, 0, jni_new_string(value));
    jni_array_set(arr, 1, jni_new_string(""));
    const char *sig = jni_native_sig(CALLBACK_CLASS, "nativeCallback");
    bool ok;
    if (sig && strchr(sig, ')') && sig[1] == 'J') ok = jni_call_static(CALLBACK_CLASS, "nativeCallback", sig, NULL, (int64_t)c->id, arr);
    else if (sig) ok = jni_call_static(CALLBACK_CLASS, "nativeCallback", sig, NULL, (int)c->id, arr);
    else if (c->type == 'J') ok = jni_call_static(CALLBACK_CLASS, "nativeCallback", "(J[Ljava/lang/Object;)V", NULL, (int64_t)c->id, arr);
    else ok = jni_call_static(CALLBACK_CLASS, "nativeCallback", "(I[Ljava/lang/Object;)V", NULL, (int)c->id, arr);
    jni_pop_frame();
    LOGI("nimble", "%s: answered callback %lld (%s)", what, (long long)c->id, ok ? "delivered" : "the game has no nativeCallback");
    return ok;
}

// requestSafetyNetAttestation(..., callback): the answer of a phone without Play Services. The callback is an
// object made with its id (Untapped: Nimble makes it with NewObject and a small number); if the id comes as a
// number argument instead, that is used.
static jvalue n_safetynet(ARGS) {
    (void)self;
    for (int i = 0; i < m->nargs; i++)
        if (m->argt[i] == 'L' && callback_of(a[i].l)) { deliver(a[i].l, "", "SafetyNet attestation"); return V_INT(0); }
    for (int i = 0; i < m->nargs; i++) {
        if (m->argt[i] != 'I' && m->argt[i] != 'J') continue;
        jobject tmp = jni_new_object(CALLBACK_CLASS);
        CbObj *c = calloc(1, sizeof *c);
        c->type = m->argt[i];
        c->id = m->argt[i] == 'J' ? a[i].j : (jlong)a[i].i;
        jni_obj_set_payload(tmp, c, cb_free);
        deliver(tmp, "", "SafetyNet attestation (id argument)");
        return V_INT(0);
    }
    LOGW("nimble", "SafetyNet attestation asked without a callback we know (%s)", m->sig);
    return V_INT(0);
}

// Enum constants: a static field whose type is its own class (Persistence$Storage.DOCUMENT and the like)
static jobject enum_constant(const char *cls, const char *name) {
    static struct { char cls[128], name[64]; jobject o; } k[64];
    static int nk;
    int ordinal = 0;
    for (int i = 0; i < nk; i++) {
        if (!strcmp(k[i].cls, cls)) {
            if (!strcmp(k[i].name, name)) return k[i].o;
            ordinal++;
        }
    }
    jobject o = enum_new(cls, ordinal);
    if (nk < 64) {
        snprintf(k[nk].cls, sizeof k[0].cls, "%s", cls);
        snprintf(k[nk].name, sizeof k[0].name, "%s", name);
        k[nk++].o = o;
    }
    return o;
}

// ---- the table ------------------------------------------------------------------------------------------------
// cls NULL: any class (the methods of our own map objects check that they are ours).
typedef struct { const char *cls, *name; JavaFn fn; } Def;
static const Def g_defs[] = {
    {"com/ea/nimble/Log", "getComponent", n_log_component},
    {"com/ea/nimble/ILog", "getThresholdLevel", n_log_threshold},
    {"com/ea/nimble/ILog", "writeWithTitle", n_log_write},
    {"com/ea/nimble/ILog", "writeWithSource", n_log_write},
    {"com/ea/nimble/ILog", "write", n_log_write},
    {"com/ea/nimble/Log", "write", n_log_write},
    {"com/ea/nimble/Log", "writeWithTitle", n_log_write},
    {NULL, "setPlayerId", n_set_player_id},
    {NULL, "getPlayerIdMap", n_get_player_id_map},
    {"java/util/Map", "entrySet", n_entry_set},
    {"java/util/HashMap", "entrySet", n_entry_set},
    {"java/util/Map", "size", n_map_size},
    {"java/util/HashMap", "size", n_map_size},
    {"java/util/Map", "get", n_map_get},
    {"java/util/HashMap", "get", n_map_get},
    {"java/util/Set", "iterator", n_iterator},
    {"java/util/Iterator", "hasNext", n_has_next},
    {"java/util/Iterator", "next", n_next},
    {"java/util/Map$Entry", "getKey", n_entry_key},
    {"java/util/Map$Entry", "getValue", n_entry_value},
    {NULL, "getCurrentSynergyId", n_synergy_id},
    {NULL, "getSynergyId", n_synergy_id},
    // Nimble's environment, network and persistence (Untapped's answers)
    {NULL, "isDataAvailable", n_true},
    {NULL, "getServerUrlWithKey", n_server_url},
    {NULL, "getHttpProxy", n_empty},
    {NULL, "getDeviceInfo", n_json_empty},
    {NULL, "getCarrier", n_empty},
    {NULL, "isNetworkWifi", n_true},
    {NULL, "isDeviceRooted", n_false},
    {NULL, "isAppCracked", n_false},
    {NULL, "configValueExists", n_false},
    {NULL, "isFeatureDisabled", n_false},
    {NULL, "getParameter", n_value_by_key},
    {NULL, "getStringValue", n_value_by_key},
    {"com/ea/nimble/Persistence", "getValue", n_value_by_key},
    {"com/ea/nimble/Persistence", "setValue", n_set_value},
    {"com/ea/nimble/Persistence", "synchronize", n_nothing},
    {NULL, "getPersistenceForNimbleComponent", n_persistence},
    {NULL, "getComponentId", n_component_id},
    {NULL, "getNexusClientId", n_client_id},
    {NULL, "getNexusClientSecret", n_client_secret},
    {NULL, "getNucleusClientId", n_client_id},
    {NULL, "getNucleusClientSecret", n_client_secret},
    {"com/ea/nimble/Log", "getComponent", n_log_component},
    {"com/ea/nimble/IApplicationEnvironment", "getCachePath", n_cache_path},
    {"com/ea/nimble/IApplicationEnvironment", "getTempPath", n_cache_path},
    {"com/ea/nimble/IApplicationEnvironment", "getDocumentPath", n_files_path},
    {"com/ea/nimble/Persistence", "setEncryption", n_nothing},
    {"com/ea/nimble/ISynergyEnvironment", "getTrackingPostInterval", n_hour},   // tracking is off anyway
    {"com/ea/nimble/tracking/ITracking", "addCustomSessionData", n_nothing},
    {"com/ea/nimble/Utility", "registerReceiver", n_nothing},          // no other Java part sends it anything
    {"com/ea/nimble/Utility", "unregisterReceiver", n_nothing},
    {"com/ea/nimble/Utility", "sendBroadcast", n_nothing},
    {"com/ea/nimble/Utility", "sendBroadcastSerializable", n_nothing},
    {"java/util/HashMap", "<init>", n_map_new},
    {"java/util/HashMap", "put", n_map_put},
    {"java/util/Map", "put", n_map_put},
    {"java/util/HashMap", "containsKey", n_map_contains},
    {"java/util/Map", "containsKey", n_map_contains},
    {"java/lang/Integer", "valueOf", n_box},
    {"java/lang/Long", "valueOf", n_box},
    {"java/lang/Boolean", "valueOf", n_box},
    {"java/lang/Float", "valueOf", n_box},
    {"java/lang/Double", "valueOf", n_box},
    {NULL, "intValue", n_unbox},
    {NULL, "longValue", n_unbox},
    {NULL, "booleanValue", n_unbox},
    {NULL, "floatValue", n_unbox},
    {NULL, "doubleValue", n_unbox},
    {"com/ea/nimble/bridge/NimbleCppComponentRegistrar", "register", n_register_component},
    {NULL, "ordinal", n_ordinal},
    {NULL, "requestSafetyNetAttestation", n_safetynet},
};

JavaFn java_find_method_more(const char *cls, const char *name, const char *sig) {
    // getStatus: Nimble's network state when it returns an object (an enum); other getStatus are not ours
    if (!strcmp(name, "getStatus")) return sig && strstr(sig, ")L") ? n_net_status : NULL;
    // toString of our boxed numbers (other toString answers live in java_side.c)
    if (!strcmp(name, "toString") && cls && (!strcmp(cls, "java/lang/Integer") || !strcmp(cls, "java/lang/Long") ||
        !strcmp(cls, "java/lang/Boolean") || !strcmp(cls, "java/lang/Float") || !strcmp(cls, "java/lang/Double")))
        return n_box_text;
    if (!strcmp(name, "getComponent") && cls && !strncmp(cls, "com/ea/nimble/", 14) && sig && strstr(sig, ")L") &&
        strcmp(cls, "com/ea/nimble/Log"))
        return n_component;
    // Nimble's callback objects (BaseNativeCallback and any other callback class it makes with a number)
    if (!strcmp(name, "<init>") && cls && strstr(cls, "com/ea/nimble/") && strstr(cls, "Callback") && sig &&
        (sig[1] == 'I' || sig[1] == 'J'))
        return n_callback_new;
    for (size_t i = 0; i < sizeof g_defs / sizeof g_defs[0]; i++)
        if ((!g_defs[i].cls || (cls && !strcmp(cls, g_defs[i].cls))) && !strcmp(name, g_defs[i].name)) return g_defs[i].fn;
    return NULL;
}

bool java_field_default_more(const char *cls, const char *name, const char *sig, jvalue *out) {
    // Nimble's error domain: a name it puts on its errors
    if (!strcmp(cls, "com/ea/nimble/Error") && !strcmp(name, "ERROR_DOMAIN")) {
        static jobject domain;
        if (!domain) { domain = jni_new_string("NimbleError"); domain->permanent = true; }
        out->j = 0;
        out->l = domain;
        return true;
    }
    // an enum constant: "L" + its own class + ";"
    size_t n = strlen(cls);
    if (sig && sig[0] == 'L' && !strncmp(sig + 1, cls, n) && !strcmp(sig + 1 + n, ";")) {
        out->j = 0;
        out->l = enum_constant(cls, name);
        return true;
    }
    return false;
}

