// The Java stand-ins (src/jni/java_nimble.c, jni_natives.c) on the PC bench: Nimble's log, the player id
// map the game walks with entrySet / iterator / hasNext / next / getKey / getValue, the synergy id, Nimble's
// environment and callbacks, its C++ components' lifecycle, boxed numbers and HashMap.
#include "../src/jni/jni.h"
#include "../src/jni/java_side.h"
#include "../src/core/log.h"
#include <stdio.h>
#include <string.h>

// The picture of the screen needs the graphics, which these tests are without
static char g_shot[400];
bool gl_save_screen(const char *path) { snprintf(g_shot, sizeof g_shot, "%s", path); return true; }

static int g_pass, g_fail;
#define CHECK(c) do { if (c) g_pass++; else { g_fail++; fprintf(stderr, "FAILED %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// Stands in for the game's BaseNativeCallback.nativeCallback(env, class, id, Object[] result)
static int g_cb_calls, g_cb_id, g_cb_items;
static bool g_cb_empty;
static void fake_native_callback(void *env, void *cls, int id, jobject result) {
    (void)env; (void)cls;
    g_cb_calls++;
    g_cb_id = id;
    g_cb_items = jni_is_ours(result) && result->kind == JK_ARRAY ? result->count : -1;
    g_cb_empty = g_cb_items == 2 && !strcmp(jni_string_utf(((jobject *)result->data)[0]), "") &&
                 !strcmp(jni_string_utf(((jobject *)result->data)[1]), "");
}

// Stands in for the game's NimbleCppComponentRegistrar$NimbleCppComponent.restore(env, thiz): asks which
// component it was called on, as the game does (getComponentId on the object)
static char g_restored[256];
static void fake_restore(void *env, jobject thiz) {
    (void)env;
    JavaFn id = java_find_method("com/ea/nimble/bridge/NimbleCppComponentRegistrar", "getComponentId",
                                 "(Lcom/ea/nimble/bridge/NimbleCppComponentRegistrar$NimbleCppComponent;)Ljava/lang/String;");
    struct JMethod m;
    memset(&m, 0, sizeof m);
    m.nargs = 1; m.argt[0] = 'L';
    jvalue arg = { .l = thiz };
    jvalue r = id ? id(NULL, &arg, &m) : (jvalue){ .j = 0 };
    const char *name = jni_string_utf(r.l);
    if (name && strlen(g_restored) + strlen(name) + 2 < sizeof g_restored) { strcat(g_restored, name); strcat(g_restored, ";"); }
}

static jvalue call(const char *cls, const char *name, const char *argt, jobject self, jvalue *args) {
    struct JMethod m;
    memset(&m, 0, sizeof m);
    m.nargs = (int)strlen(argt);
    memcpy(m.argt, argt, (size_t)m.nargs);
    JavaFn fn = java_find_method(cls, name, "()V");
    if (!fn) { fprintf(stderr, "no answer for %s.%s\n", cls, name); jvalue z = { .j = 0 }; return z; }
    return fn(self, args, &m);
}

int main(void) {
    log_init(NULL);
    jni_init();
    java_init();
    jvalue a[4];

    // Nimble's log
    jvalue ilog = call("com/ea/nimble/Log", "getComponent", "", NULL, a);
    CHECK(ilog.l && jni_is_ours(ilog.l));
    CHECK(call("com/ea/nimble/ILog", "getThresholdLevel", "", ilog.l, a).i == 0);
    jobject items = jni_new_array('L', 2);
    jni_array_set(items, 0, jni_new_string("first"));
    jni_array_set(items, 1, jni_new_string("second"));
    a[0].i = 300; a[1].l = jni_new_string("Title"); a[2].l = jni_new_string("format %s"); a[3].l = items;
    call("com/ea/nimble/ILog", "writeWithTitle", "ILLL", ilog.l, a);       // logged as [nimble]

    // the player id map: empty, then two ids, read back the way the game walks it
    jvalue map = call("com/ea/nimble/ApplicationEnvironment", "getPlayerIdMap", "", NULL, a);
    CHECK(map.l && call("java/util/Map", "size", "", map.l, a).i == 0);
    a[0].l = jni_new_string("NUCLEUS"); a[1].l = jni_new_string("1000123");
    call("com/ea/nimble/IApplicationEnvironment", "setPlayerId", "LL", NULL, a);
    a[0].l = jni_new_string("SYNERGY"); a[1].l = jni_new_string("abc");
    call("com/ea/nimble/IApplicationEnvironment", "setPlayerId", "LL", NULL, a);
    a[0].l = jni_new_string("NUCLEUS"); a[1].l = jni_new_string("1000999");      // replaced
    call("com/ea/nimble/IApplicationEnvironment", "setPlayerId", "LL", NULL, a);
    map = call("com/ea/nimble/ApplicationEnvironment", "getPlayerIdMap", "", NULL, a);
    CHECK(call("java/util/HashMap", "size", "", map.l, a).i == 2);
    jvalue set = call("java/util/Map", "entrySet", "", map.l, a);
    jvalue it = call("java/util/Set", "iterator", "", set.l, a);
    int seen = 0;
    bool nucleus_ok = false, synergy_ok = false;
    while (call("java/util/Iterator", "hasNext", "", it.l, a).z && seen < 5) {
        jvalue e = call("java/util/Iterator", "next", "", it.l, a);
        const char *k = jni_string_utf(call("java/util/Map$Entry", "getKey", "", e.l, a).l);
        const char *v = jni_string_utf(call("java/util/Map$Entry", "getValue", "", e.l, a).l);
        if (k && v && !strcmp(k, "NUCLEUS")) nucleus_ok = !strcmp(v, "1000999");
        if (k && v && !strcmp(k, "SYNERGY")) synergy_ok = !strcmp(v, "abc");
        seen++;
    }
    CHECK(seen == 2 && nucleus_ok && synergy_ok);
    CHECK(call("java/util/Iterator", "next", "", it.l, a).l == NULL);      // past the end
    a[0].l = jni_new_string("SYNERGY");
    CHECK(!strcmp(jni_string_utf(call("java/util/Map", "get", "L", map.l, a).l), "abc"));
    CHECK(call("java/util/Set", "iterator", "", map.l, a).l == NULL);       // a map is not an entry set
    CHECK(call("java/util/Iterator", "hasNext", "", ilog.l, a).z == false);  // not one of the map's objects

    // the synergy id: the telemetry id the game stored itself
    CHECK(call("com/ea/simpsons/ScorpioJNI", "getCurrentSynergyId", "", NULL, a).l == NULL);
    // the volumes of a first start come from the manifest; what is there already stays
    java_first_volumes("Foo=1\nSliderMusic=0.5\nSliderSFX=1.0\n");
    CHECK(!strcmp(java_pref_get("slider_music"), "0.500") && !strcmp(java_pref_get("play_music"), "true") && !strcmp(java_pref_get("slider_sfx"), "1.000"));
    java_pref_set("slider_music", "0.200");
    java_first_volumes("SliderMusic=0.9\n");
    CHECK(!strcmp(java_pref_get("slider_music"), "0.200"));
    java_pref_set("telemetryId", "42:tel");
    CHECK(!strcmp(jni_string_utf(call("com/ea/simpsons/ScorpioJNI", "getCurrentSynergyId", "", NULL, a).l), "42:tel"));

    // Nimble's environment and network (0.1.9)
    CHECK(call("com/ea/nimble/SynergyEnvironmentImpl", "isDataAvailable", "", NULL, a).z);
    a[0].l = jni_new_string("nexus.connect");
    CHECK(!strcmp(jni_string_utf(call("com/ea/nimble/SynergyEnvironmentImpl", "getServerUrlWithKey", "L", NULL, a).l),
                  "http://nimble.tsto.local"));
    {
        struct JMethod m;
        memset(&m, 0, sizeof m);
        m.sig = "()Lcom/ea/nimble/Network$Status;";
        JavaFn st = java_find_method("com/ea/nimble/Network", "getStatus", m.sig);
        CHECK(st != NULL && java_find_method("x/Y", "getStatus", "()I") == NULL);   // only the enum one
        jvalue status = st ? st(NULL, a, &m) : (jvalue){ .j = 0 };
        CHECK(status.l && !strcmp(status.l->cls->name, "com/ea/nimble/Network$Status"));
        CHECK(call("com/ea/nimble/Network$Status", "ordinal", "", status.l, a).i == 3);
    }
    CHECK(!strcmp(jni_string_utf(call("com/ea/nimble/NetworkImpl", "getHttpProxy", "", NULL, a).l), ""));

    // enum constants and Nimble's persistence
    {
        jclass st = jni_find_class("com/ea/nimble/Persistence$Storage");
        struct JField f1 = { st, "DOCUMENT", "Lcom/ea/nimble/Persistence$Storage;", true, false };
        struct JField f2 = { st, "CACHE", "Lcom/ea/nimble/Persistence$Storage;", true, false };
        jvalue d1, d2, d3;
        CHECK(java_field_default(st, &f1, &d1) && java_field_default(st, &f2, &d2) && java_field_default(st, &f1, &d3));
        CHECK(d1.l && d1.l == d3.l && d1.l != d2.l);
        CHECK(call("x", "ordinal", "", d1.l, a).i == 0 && call("x", "ordinal", "", d2.l, a).i == 1);
        struct JField f3 = { st, "count", "I", true, false };
        CHECK(!java_field_default(st, &f3, &d1));                                      // not an enum constant
        struct JMethod pm;
        memset(&pm, 0, sizeof pm);
        pm.sig = "(Ljava/lang/String;Lcom/ea/nimble/Persistence$Storage;)Lcom/ea/nimble/Persistence;";
        pm.nargs = 2; pm.argt[0] = 'L'; pm.argt[1] = 'L';
        JavaFn get_store = java_find_method("com/ea/nimble/PersistenceService", "getPersistenceForNimbleComponent", pm.sig);
        a[0].l = jni_new_string("com.ea.nimble.synergyidmanager"); a[1].l = d2.l;
        jvalue store = get_store ? get_store(NULL, a, &pm) : (jvalue){ .j = 0 };
        CHECK(store.l && !strcmp(store.l->cls->name, "com/ea/nimble/Persistence"));
        jvalue store2 = get_store ? get_store(NULL, a, &pm) : (jvalue){ .j = 0 };
        CHECK(store2.l == store.l);                                                    // one per component
        a[0].l = jni_new_string("anonymousSynergyId"); a[1].l = jni_new_string("A-123");
        call("com/ea/nimble/Persistence", "setValue", "LL", store.l, a);
        a[0].l = jni_new_string("anonymousSynergyId");
        CHECK(!strcmp(jni_string_utf(call("com/ea/nimble/Persistence", "getValue", "L", store.l, a).l), "A-123"));
        CHECK(!strcmp(jni_string_utf(call("com/ea/nimble/SynergyEnvironmentImpl", "getParameter", "L", NULL, a).l), "A-123"));
        a[0].l = jni_new_string("never-set");
        CHECK(call("com/ea/nimble/Persistence", "getValue", "L", store.l, a).l == NULL);
    }

    // Nimble's callbacks: the SafetyNet attestation is answered at once, empty, through nativeCallback
    jni_register_native("com/ea/nimble/bridge/BaseNativeCallback", "nativeCallback", "(I[Ljava/lang/Object;)V", (void *)fake_native_callback);
    {
        struct JMethod ctor;
        memset(&ctor, 0, sizeof ctor);
        ctor.sig = "(I)V"; ctor.nargs = 1; ctor.argt[0] = 'I';
        JavaFn init = java_find_method("com/ea/nimble/bridge/BaseNativeCallback", "<init>", ctor.sig);
        jobject cb = jni_new_object("com/ea/nimble/bridge/BaseNativeCallback");
        a[0].i = 77;
        if (init) init(cb, a, &ctor);
        a[0].l = jni_new_string("nonce"); a[1].l = cb;
        call("com/ea/nimble/nexus/NimbleNexusServiceImpl", "requestSafetyNetAttestation", "LL", NULL, a);
        CHECK(g_cb_calls == 1 && g_cb_id == 77 && g_cb_items == 2 && g_cb_empty);
        JavaFn plain = java_find_method("some/Other", "<init>", "()V");
        CHECK(plain != NULL && plain != init);                                       // other constructors unchanged
        CHECK(java_find_method("com/ea/nimble/bridge/NimbleCallbackOther", "<init>", "(J)V") == init);
        a[0].l = jni_new_string("nonce"); a[1].i = 91;                                  // the id as a number argument
        call("com/ea/nimble/nexus/X", "requestSafetyNetAttestation", "LI", NULL, a);
        CHECK(g_cb_calls == 2 && g_cb_id == 91);
    }

    // the callback's array keeps its own references: the texts outlive the frame they were made in, and
    // releasing everything frees each object once (0.2.0: a double free here crashed the anonymous login)
    {
        jni_push_frame();
        jobject arr = jni_new_array('L', 1);
        jni_array_set(arr, 0, jni_new_string("kept"));
        jobject keep = arr;
        keep->refs++;                                  // held past the frame, as a global reference would be
        jni_pop_frame();
        jobject t = ((jobject *)keep->data)[0];
        CHECK(jni_is_ours(t) && jni_string_utf(t) && !strcmp(jni_string_utf(t), "kept"));
    }

    // Nimble's C++ components: registered by name, then setup and restore called on each, in order; each
    // native asks which component it is and gets its name back
    {
        a[0].l = jni_new_string("com.ea.nimble.cpp.tracker.pin");
        call("com/ea/nimble/bridge/NimbleCppComponentRegistrar", "register", "L", NULL, a);
        a[0].l = jni_new_string("com.ea.nimble.cpp.nexusservice");
        call("com/ea/nimble/bridge/NimbleCppComponentRegistrar", "register", "L", NULL, a);
        a[0].l = jni_new_string("com.ea.nimble.cpp.tracker.pin");                     // twice: kept once
        call("com/ea/nimble/bridge/NimbleCppComponentRegistrar", "register", "L", NULL, a);
        jni_register_native("com/ea/nimble/bridge/NimbleCppComponentRegistrar$NimbleCppComponent", "restore", "()V",
                            (void *)fake_restore);
        java_nimble_lifecycle("restore");
        CHECK(!strcmp(g_restored, "com.ea.nimble.cpp.tracker.pin;com.ea.nimble.cpp.nexusservice;"));
        java_nimble_lifecycle("teardown");                                           // a step the game lacks: harmless
    }

    // JNI names: an inner class's '$' and an underscore are spelled out
    {
        char n[200];
        CHECK(!strcmp(jni_native_name("com/ea/nimble/bridge/NimbleCppComponentRegistrar$NimbleCppComponent", "restore", n, sizeof n),
                      "Java_com_ea_nimble_bridge_NimbleCppComponentRegistrar_00024NimbleCppComponent_restore"));
        CHECK(!strcmp(jni_native_name("a_b/C", "do_it", n, sizeof n), "Java_a_1b_C_do_1it"));
    }

    // Nimble's components (any com/ea/nimble X.getComponent()) are one object per class
    {
        struct JMethod m;
        memset(&m, 0, sizeof m);
        m.sig = "()Lcom/ea/nimble/ISynergyEnvironment;";
        JavaFn gc = java_find_method("com/ea/nimble/SynergyEnvironment", "getComponent", m.sig);
        jvalue c1 = gc ? gc(NULL, a, &m) : (jvalue){ .j = 0 }, c2 = gc ? gc(NULL, a, &m) : (jvalue){ .j = 0 };
        CHECK(c1.l && c1.l == c2.l && !strcmp(c1.l->cls->name, "com/ea/nimble/ISynergyEnvironment"));
        CHECK(jni_string_utf(call("com/ea/nimble/ISynergyEnvironment", "getNexusClientId", "", c1.l, a).l)[0] != 0);
    }

    // boxed numbers and HashMap (Nimble builds maps of them for its broadcasts)
    {
        struct JMethod m;
        memset(&m, 0, sizeof m);
        m.nargs = 1; m.argt[0] = 'J'; m.ret = 'L';
        m.cls = jni_find_class("java/lang/Long");
        JavaFn box = java_find_method("java/lang/Long", "valueOf", "(J)Ljava/lang/Long;");
        a[0].j = 1234567890123LL;
        jvalue big = box ? box(NULL, a, &m) : (jvalue){ .j = 0 };
        CHECK(big.l && !strcmp(big.l->cls->name, "java/lang/Long"));
        struct JMethod u;
        memset(&u, 0, sizeof u);
        u.ret = 'J';
        JavaFn unbox = java_find_method("java/lang/Long", "longValue", "()J");
        CHECK(unbox && unbox(big.l, a, &u).j == 1234567890123LL);
        CHECK(!strcmp(jni_string_utf(call("java/lang/Long", "toString", "", big.l, a).l), "1234567890123"));
        jobject hm = jni_new_object("java/util/HashMap");
        call("java/util/HashMap", "<init>", "", hm, a);
        a[0].l = jni_new_string("when"); a[1].l = big.l;
        call("java/util/HashMap", "put", "LL", hm, a);
        a[0].l = jni_new_string("what"); a[1].l = jni_new_string("first");
        call("java/util/Map", "put", "LL", hm, a);
        a[0].l = jni_new_string("what"); a[1].l = jni_new_string("second");         // replaced
        call("java/util/Map", "put", "LL", hm, a);
        CHECK(call("java/util/Map", "size", "", hm, a).i == 2);
        a[0].l = jni_new_string("when");
        CHECK(!strcmp(jni_string_utf(call("java/util/Map", "get", "L", hm, a).l), "1234567890123"));
        CHECK(call("java/util/Map", "containsKey", "L", hm, a).z);
        a[0].l = jni_new_string("what");
        CHECK(!strcmp(jni_string_utf(call("java/util/HashMap", "get", "L", hm, a).l), "second"));
        a[0].l = jni_new_string("nope");
        CHECK(!call("java/util/Map", "containsKey", "L", hm, a).z);
    }

    printf("java tests: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail != 0;
}
