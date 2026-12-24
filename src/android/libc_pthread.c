// Threads and locks.
//
// The Vita lets an app have 2048 kernel objects in all (semaphores, mutexes, conditions, callbacks and so on) and
// refuses every new one after that (0x8002450D). Each pthread mutex is one there, a condition five, a read/write lock
// seven. The game keeps some 2100 mutexes once it has gone through its 1048 packages: up to 0.2.4 the limit was reached
// just before the title, and the next one who needed an object, the Vita's shader compiler, failed: a crash.
// So the game's mutexes and read/write locks are plain memory here, and a thread that has to wait for one sleeps in one
// of a few places that all of them share. Only its conditions (about a dozen) are host objects.
#include "bionic.h"
#include "../core/log.h"
#include "../platform/platform.h"
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

_Static_assert(sizeof(pthread_t) == 4, "Android's pthread_t is 4 bytes");
_Static_assert(sizeof(pthread_key_t) == 4, "Android's pthread_key_t is 4 bytes");

#define DEFAULT_STACK (1024 * 1024)
#define MADE_MIN 0x10000u                       // values below this are initializers, not pointers

static pthread_mutex_t g_lazy = PTHREAD_MUTEX_INITIALIZER;   // guards making objects on first use

static int ret_code(int host_ret) { return host_ret ? bionic_errno_from_host(host_ret) : 0; }

// ---- where threads sleep ------------------------------------------------------------------------------
// A place belongs to every lock whose address leads to it. Who is woken there looks again whether it was meant.
typedef struct { pthread_mutex_t lock; pthread_cond_t woken; } Place;
enum { PLACES = 32 };
static Place g_places[PLACES] = { [0 ... PLACES - 1] = { PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER } };

static Place *place_of(const void *lock) { uint32_t a = (uint32_t)(uintptr_t)lock >> 2; return &g_places[(a ^ a >> 5 ^ a >> 11) % PLACES]; }

// ---- mutexes -------------------------------------------------------------------------------------
// The game's mutex is 4 bytes. A normal one (Android's initializer is 0) needs no more than its state in there. A
// recursive or error-checking one (0x4000, 0x8000 until its first use) becomes a pointer to an OwnedMutex.
enum { B_MUTEX_NORMAL = 0, B_MUTEX_RECURSIVE = 1, B_MUTEX_ERRORCHECK = 2 };
enum { FREE = 0, TAKEN = 1, WAITED_FOR = 2 };                                // the state of a mutex
typedef struct { uint32_t state, type, owner, depth; } OwnedMutex;
static int g_nowned;

static bool state_try(uint32_t *state) {
    uint32_t expect = FREE;
    return __atomic_compare_exchange_n(state, &expect, TAKEN, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}
static void state_take(uint32_t *state) {
    if (state_try(state)) return;
    Place *p = place_of(state);
    pthread_mutex_lock(&p->lock);
    while (__atomic_exchange_n(state, WAITED_FOR, __ATOMIC_ACQUIRE) != FREE) pthread_cond_wait(&p->woken, &p->lock);
    pthread_mutex_unlock(&p->lock);
}
static void state_free(uint32_t *state) {
    if (__atomic_exchange_n(state, FREE, __ATOMIC_RELEASE) != WAITED_FOR) return;
    Place *p = place_of(state);                  // only the address counts now: the mutex may be another thread's already, or gone
    pthread_mutex_lock(&p->lock);
    pthread_cond_broadcast(&p->woken);
    pthread_mutex_unlock(&p->lock);
}

static OwnedMutex *owned_make(int type) {
    OwnedMutex *m = calloc(1, sizeof *m);
    m->type = (uint32_t)type;
    __atomic_add_fetch(&g_nowned, 1, __ATOMIC_RELAXED);
    return m;
}
// NULL: a normal mutex, whose state is the slot itself
static OwnedMutex *owned_get(uint32_t *slot) {
    uint32_t v = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (v >= MADE_MIN) return (OwnedMutex *)(uintptr_t)v;
    if (v <= WAITED_FOR) return NULL;
    pthread_mutex_lock(&g_lazy);
    v = *slot;
    if (v < MADE_MIN) {
        v = (uint32_t)(uintptr_t)owned_make(((v >> 14) & 3) == 1 ? B_MUTEX_RECURSIVE : B_MUTEX_ERRORCHECK);
        __atomic_store_n(slot, v, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_lazy);
    return (OwnedMutex *)(uintptr_t)v;
}
static uint32_t me(void) { return (uint32_t)(uintptr_t)pthread_self(); }

static int bx_mutexattr_init(int *a) { *a = B_MUTEX_NORMAL; return 0; }
static int bx_mutexattr_destroy(int *a) { (void)a; return 0; }
static int bx_mutexattr_settype(int *a, int type) {
    if (type < 0 || type > 2) return B_EINVAL;
    *a = type;
    return 0;
}

static int bx_mutex_init(uint32_t *slot, const int *attr) {
    *slot = attr && *attr != B_MUTEX_NORMAL ? (uint32_t)(uintptr_t)owned_make(*attr) : FREE;
    return 0;
}
static int bx_mutex_destroy(uint32_t *slot) {
    if (*slot >= MADE_MIN) {
        free((void *)(uintptr_t)*slot);
        __atomic_sub_fetch(&g_nowned, 1, __ATOMIC_RELAXED);
    }
    *slot = FREE;
    return 0;
}
static int bx_mutex_lock(uint32_t *slot) {
    OwnedMutex *m = owned_get(slot);
    if (!m) { state_take(slot); return 0; }
    uint32_t self = me();
    if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) == self) {              // only this thread itself can have written that
        if (m->type == B_MUTEX_ERRORCHECK) return B_EDEADLK;
        m->depth++;
        return 0;
    }
    state_take(&m->state);
    __atomic_store_n(&m->owner, self, __ATOMIC_RELAXED);
    m->depth = 1;
    return 0;
}
static int bx_mutex_trylock(uint32_t *slot) {
    OwnedMutex *m = owned_get(slot);
    if (!m) return state_try(slot) ? 0 : B_EBUSY;
    uint32_t self = me();
    if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) == self && m->type == B_MUTEX_RECURSIVE) { m->depth++; return 0; }
    if (!state_try(&m->state)) return B_EBUSY;
    __atomic_store_n(&m->owner, self, __ATOMIC_RELAXED);
    m->depth = 1;
    return 0;
}
static int bx_mutex_unlock(uint32_t *slot) {
    uint32_t v = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (v <= WAITED_FOR) { state_free(slot); return 0; }
    if (v < MADE_MIN) return 0;                                              // never used, so not locked
    OwnedMutex *m = (OwnedMutex *)(uintptr_t)v;
    if (__atomic_load_n(&m->owner, __ATOMIC_RELAXED) != me()) return B_EPERM;
    if (--m->depth) return 0;
    __atomic_store_n(&m->owner, 0, __ATOMIC_RELAXED);
    state_free(&m->state);
    return 0;
}

// ---- condition variables --------------------------------------------------------------------------
// A thread that waited may destroy the condition the moment it is done, while the thread that signals it is still
// inside that call (it signals after it let go of the mutex). Android's calls allow for that: they touch nothing
// but those 4 bytes. A host's do not: the Vita's pthread_cond_destroy() (pthread-embedded) then returns with the
// lock of its list of conditions still held, and every later pthread_cond_init() waits for it for ever; it also
// sleeps 2 ms or more each time. So a host condition is never destroyed here: once the game destroys its own, it is
// kept aside and used again for a new one, at the earliest a second later and with nobody waiting on it any more. A
// late signal then at most wakes a thread for nothing, which conditions may do.
typedef struct HostCond {
    pthread_cond_t c;
    pthread_mutex_t lock;                        // the host's mutex for c: the game's own is only a few bytes of memory
    int waiting;                                 // threads inside a wait
    uint64_t left_at;                            // when the game destroyed its condition
    struct HostCond *next;                       // in the queue of those left
} HostCond;
enum { COND_CHUNK = 256, COND_CHUNKS = 64, REST_MS = 1000 };
static HostCond *g_conds[COND_CHUNKS];           // all of them, never freed
static int g_nconds;
static HostCond *g_left, *g_left_last;           // the ones the game is done with, oldest first

// The host condition a slot's value stands for, or NULL (an initializer, or memory that is something else by now)
static HostCond *cond_at(uint32_t v) {
    int n = __atomic_load_n(&g_nconds, __ATOMIC_ACQUIRE);
    for (int k = 0; k * COND_CHUNK < n; k++) {
        uint32_t off = v - (uint32_t)(uintptr_t)g_conds[k];
        if (off < COND_CHUNK * sizeof(HostCond)) return off % sizeof(HostCond) ? NULL : g_conds[k] + off / sizeof(HostCond);
    }
    return NULL;
}

static HostCond *cond_make(void) {               // with g_lazy held
    HostCond *h;
    bool full = g_nconds == COND_CHUNKS * COND_CHUNK;
    while ((h = g_left) && (full || plat_ms() - h->left_at > REST_MS)) {
        g_left = h->next;
        if (!g_left) g_left_last = NULL;
        h->next = NULL;
        if (!__atomic_load_n(&h->waiting, __ATOMIC_ACQUIRE)) return h;       // (else: some thread waits on it for ever)
    }
    int k = g_nconds / COND_CHUNK, i = g_nconds % COND_CHUNK;
    if (full) { LOGE("thread", "more than %d conditions at once", COND_CHUNKS * COND_CHUNK); log_flush(); abort(); }
    if (!i) g_conds[k] = calloc(COND_CHUNK, sizeof(HostCond));
    h = &g_conds[k][i];
    pthread_cond_init(&h->c, NULL);
    pthread_mutex_init(&h->lock, NULL);
    __atomic_store_n(&g_nconds, g_nconds + 1, __ATOMIC_RELEASE);
    return h;
}

static HostCond *cond_get(uint32_t *slot) {      // made if need be
    HostCond *h = cond_at(__atomic_load_n(slot, __ATOMIC_ACQUIRE));
    if (h) return h;
    pthread_mutex_lock(&g_lazy);
    h = cond_at(*slot);
    if (!h) {
        h = cond_make();
        __atomic_store_n(slot, (uint32_t)(uintptr_t)h, __ATOMIC_RELEASE);
    }
    pthread_mutex_unlock(&g_lazy);
    return h;
}

static int bx_cond_init(uint32_t *slot, const void *attr) {
    (void)attr;
    pthread_mutex_lock(&g_lazy);
    __atomic_store_n(slot, (uint32_t)(uintptr_t)cond_make(), __ATOMIC_RELEASE);
    pthread_mutex_unlock(&g_lazy);
    return 0;
}
static int bx_cond_destroy(uint32_t *slot) {
    pthread_mutex_lock(&g_lazy);
    HostCond *h = cond_at(*slot);
    *slot = 0;
    if (h) {
        h->left_at = plat_ms();
        h->next = NULL;
        if (g_left_last) g_left_last->next = h; else g_left = h;
        g_left_last = h;
    }
    pthread_mutex_unlock(&g_lazy);
    return 0;
}

// A thread that waits takes the condition's lock before it lets go of the game's mutex, and holds it until it sleeps:
// a signal given after that mutex was free finds it asleep. Nobody can be waiting on a condition that is not made.
static int cond_wake(uint32_t *slot, int (*wake)(pthread_cond_t *)) {
    HostCond *h = cond_at(__atomic_load_n(slot, __ATOMIC_ACQUIRE));
    if (!h || !__atomic_load_n(&h->waiting, __ATOMIC_ACQUIRE)) return 0;
    pthread_mutex_lock(&h->lock);
    int r = wake(&h->c);
    pthread_mutex_unlock(&h->lock);
    return ret_code(r);
}
static int bx_cond_signal(uint32_t *slot) { return cond_wake(slot, pthread_cond_signal); }
static int bx_cond_broadcast(uint32_t *slot) { return cond_wake(slot, pthread_cond_broadcast); }

static int cond_wait(uint32_t *c, uint32_t *m, const struct timespec *until) {
    HostCond *h = cond_get(c);
    pthread_mutex_lock(&h->lock);
    __atomic_add_fetch(&h->waiting, 1, __ATOMIC_ACQ_REL);
    bx_mutex_unlock(m);
    int r = until ? pthread_cond_timedwait(&h->c, &h->lock, until) : pthread_cond_wait(&h->c, &h->lock);
    __atomic_sub_fetch(&h->waiting, 1, __ATOMIC_ACQ_REL);
    pthread_mutex_unlock(&h->lock);
    bx_mutex_lock(m);
    return ret_code(r);
}
static int bx_cond_wait(uint32_t *c, uint32_t *m) { return cond_wait(c, m, NULL); }

// The deadline is on the game's wall clock (which the timer settings may have moved): take that
// shift off again to get the host's.
typedef struct { int32_t tv_sec, tv_nsec; } BTimespec;
static int bx_cond_timedwait(uint32_t *c, uint32_t *m, const BTimespec *abst) {
    int64_t ms = (int64_t)abst->tv_sec * 1000 + abst->tv_nsec / 1000000 - bionic_clock_offset_ms();
    struct timespec ts = { .tv_sec = (time_t)(ms / 1000), .tv_nsec = (long)(ms % 1000) * 1000000L };
    return cond_wait(c, m, &ts);
}

// ---- read/write locks (40 bytes; the first word is ours: how many read, or WRITING) ------------------------
enum { WRITING = -1 };
static int bx_rwlock_init(int *l, const void *attr) { (void)attr; memset(l, 0, 40); return 0; }
static int bx_rwlock_destroy(int *l) { *l = 0; return 0; }
static int bx_rwlock_rdlock(int *l) {
    Place *p = place_of(l);
    pthread_mutex_lock(&p->lock);
    while (*l == WRITING) pthread_cond_wait(&p->woken, &p->lock);
    ++*l;
    pthread_mutex_unlock(&p->lock);
    return 0;
}
static int bx_rwlock_wrlock(int *l) {
    Place *p = place_of(l);
    pthread_mutex_lock(&p->lock);
    while (*l) pthread_cond_wait(&p->woken, &p->lock);
    *l = WRITING;
    pthread_mutex_unlock(&p->lock);
    return 0;
}
static int bx_rwlock_unlock(int *l) {
    Place *p = place_of(l);
    pthread_mutex_lock(&p->lock);
    if (*l > 0) --*l; else *l = 0;
    if (!*l) pthread_cond_broadcast(&p->woken);
    pthread_mutex_unlock(&p->lock);
    return 0;
}

// ---- once ------------------------------------------------------------------------------------------
// 0 = not run, 1 = running, 2 = done
static int bx_once(int *once, void (*fn)(void)) {
    int st = __atomic_load_n(once, __ATOMIC_ACQUIRE);
    if (st == 2) return 0;
    int expect = 0;
    if (__atomic_compare_exchange_n(once, &expect, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        fn();
        __atomic_store_n(once, 2, __ATOMIC_RELEASE);
        return 0;
    }
    while (__atomic_load_n(once, __ATOMIC_ACQUIRE) != 2) sched_yield();
    return 0;
}

// ---- thread attributes (Android layout, 24 bytes) -----------------------------------------------------
typedef struct {
    uint32_t flags;                              // 1 = detached
    void *stack_base;
    size_t stack_size, guard_size;
    int32_t sched_policy, sched_priority;
} BAttr;
_Static_assert(sizeof(BAttr) == 24, "bionic pthread_attr_t is 24 bytes");

static int bx_attr_init(BAttr *a) {
    memset(a, 0, sizeof *a);
    a->stack_size = DEFAULT_STACK;
    a->guard_size = 4096;
    return 0;
}
static int bx_attr_destroy(BAttr *a) { (void)a; return 0; }
static int bx_attr_setdetachstate(BAttr *a, int state) {
    if (state) a->flags |= 1; else a->flags &= ~1u;
    return 0;
}
static int bx_attr_setschedpolicy(BAttr *a, int policy) { a->sched_policy = policy; return 0; }
static int bx_attr_setschedparam(BAttr *a, const int *param) { a->sched_priority = *param; return 0; }

// ---- threads ----------------------------------------------------------------------------------------
// The game starts two threads each time it saves, and forgets about them: it never waits for them or lets them go. Android
// can afford that. On the Vita a thread that has ended keeps its stack (1 MB) until someone does, and up to 0.2.5 none
// could be started any more after some 8 minutes ("pthread_create failed (11)"). So to the host every thread is one that
// nobody waits for, whose stack goes back at once; what is needed to wait for one the game's way is in a Thread. (Those
// that the game forgets about stay behind: 32 bytes each.)
typedef struct Thread {
    void *(*fn)(void *);
    void *arg, *result;
    uint32_t host;                               // the host's pthread_self() in it, once it runs
    bool ended, let_go;
    uint8_t ending;                              // see thread_ends()
    struct Thread *next;
} Thread;
static Thread *g_threads;                        // all that the game may still ask for; the game's pthread_t is a Thread's address
static pthread_mutex_t g_threads_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t g_thread_ended = PTHREAD_COND_INITIALIZER;
static pthread_key_t g_self_key;
static pthread_once_t g_self_once = PTHREAD_ONCE_INIT;

static Thread **thread_at(uint32_t t) {          // with the lock; NULL: none of ours, or gone
    for (Thread **p = &g_threads; *p; p = &(*p)->next) if ((uint32_t)(uintptr_t)*p == t) return p;
    return NULL;
}
static void thread_forget(Thread **p) { Thread *t = *p; *p = t->next; free(t); }

// Runs with the destructors of the thread's own values. The others must be done before it counts as ended, so it asks
// for another round first.
static void thread_ends(void *u) {
    Thread *t = u;
    if (!t->ending++) { pthread_setspecific(g_self_key, t); return; }
    pthread_mutex_lock(&g_threads_lock);
    t->ended = true;
    if (t->let_go) { Thread **p = thread_at((uint32_t)(uintptr_t)t); if (p) thread_forget(p); }
    pthread_cond_broadcast(&g_thread_ended);
    pthread_mutex_unlock(&g_threads_lock);
}
static void self_key_make(void) { pthread_key_create(&g_self_key, thread_ends); }

static void *thread_start(void *u) {
    Thread *t = u;
    pthread_setspecific(g_self_key, t);
    t->host = me();
    plat_thread_is(THREAD_OF_THE_GAME);
    t->result = t->fn(t->arg);
    return NULL;
}

static int bx_create(uint32_t *out, const BAttr *battr, void *(*fn)(void *), void *arg) {
    pthread_once(&g_self_once, self_key_make);
    size_t stack = battr && battr->stack_size ? battr->stack_size : DEFAULT_STACK;
    if (stack < 256 * 1024) stack = 256 * 1024;
    Thread *t = calloc(1, sizeof *t);
    if (!t) return B_EAGAIN;
    t->fn = fn;
    t->arg = arg;
    t->let_go = battr && (battr->flags & 1);
    pthread_mutex_lock(&g_threads_lock);
    t->next = g_threads;
    g_threads = t;
    pthread_mutex_unlock(&g_threads_lock);
    *out = (uint32_t)(uintptr_t)t;               // (before it runs: it may look there itself)

    pthread_attr_t a;
    pthread_attr_init(&a);
    pthread_attr_setstacksize(&a, stack);
    pthread_attr_setdetachstate(&a, PTHREAD_CREATE_DETACHED);
    pthread_t host;
    int r = pthread_create(&host, &a, thread_start, t), waited = 0;
    // No room for its stack: the game starts a thread for each package it checks, hundreds in a row, and they end soon
    for (; r && waited < 5000; waited += 5) { plat_sleep_ms(5); r = pthread_create(&host, &a, thread_start, t); }
    pthread_attr_destroy(&a);
    if (waited > 200) LOGW("thread", "a new thread had to wait %d ms for memory", waited);
    if (!r) return 0;
    LOGE("thread", "pthread_create failed (%d)", r);
    pthread_mutex_lock(&g_threads_lock);
    thread_forget(thread_at((uint32_t)(uintptr_t)t));
    pthread_mutex_unlock(&g_threads_lock);
    return ret_code(r);
}
static int bx_join(uint32_t id, void **result) {
    pthread_mutex_lock(&g_threads_lock);
    Thread **p = thread_at(id);
    int r = !p ? B_ESRCH : (*p)->let_go ? B_EINVAL : (*p)->host == me() ? B_EDEADLK : 0;
    if (!r) {
        while (!(*p)->ended) {
            pthread_cond_wait(&g_thread_ended, &g_threads_lock);
            if (!(p = thread_at(id))) break;     // two waited for it, and the other one was first
        }
        if (!p) r = B_ESRCH;
        else { if (result) *result = (*p)->result; thread_forget(p); }
    }
    pthread_mutex_unlock(&g_threads_lock);
    return r;
}
static int bx_detach(uint32_t id) {
    pthread_mutex_lock(&g_threads_lock);
    Thread **p = thread_at(id);
    int r = !p ? B_ESRCH : (*p)->let_go ? B_EINVAL : 0;
    if (!r) { (*p)->let_go = true; if ((*p)->ended) thread_forget(p); }
    pthread_mutex_unlock(&g_threads_lock);
    return r;
}
static int bx_equal(uint32_t a, uint32_t b) { return a == b; }
uint32_t bionic_thread_self(void) {              // for a thread the game did not start: the host's own name for it
    pthread_once(&g_self_once, self_key_make);
    Thread *t = pthread_getspecific(g_self_key);
    return t ? (uint32_t)(uintptr_t)t : me();
}
static void bx_exit(void *ret) {
    Thread *t = (Thread *)(uintptr_t)bionic_thread_self();
    if ((uint32_t)(uintptr_t)t != me()) t->result = ret;
    pthread_exit(NULL);
}
static int bx_kill(uint32_t t, int sig) {
    if (sig) LOGW("thread", "pthread_kill(%#x, %d) ignored", (unsigned)t, sig);
    return 0;
}

static int bx_key_create(uint32_t *key, void (*dtor)(void *)) {
    pthread_key_t k;
    int r = pthread_key_create(&k, dtor);
    if (!r) *key = (uint32_t)k;
    return ret_code(r);
}
static int bx_key_delete(uint32_t key) { return ret_code(pthread_key_delete((pthread_key_t)key)); }
static void *bx_getspecific(uint32_t key) { return pthread_getspecific((pthread_key_t)key); }
static int bx_setspecific(uint32_t key, const void *v) { return ret_code(pthread_setspecific((pthread_key_t)key, v)); }

static int bx_sched_get_priority_min(int policy) { (void)policy; return 0; }

// ---- C++ thread_local destructors (__cxa_thread_atexit_impl) -----------------------------------------
typedef struct TlsDtor { void (*fn)(void *); void *obj; struct TlsDtor *next; } TlsDtor;
static pthread_key_t g_tls_dtor_key;
static pthread_once_t g_tls_dtor_once = PTHREAD_ONCE_INIT;

static void tls_dtors_run(void *p) {
    TlsDtor *d = p;
    while (d) {                                  // newest first, as C++ requires
        TlsDtor *next = d->next;
        d->fn(d->obj);
        free(d);
        d = next;
    }
}
static void tls_dtor_key_init(void) { pthread_key_create(&g_tls_dtor_key, tls_dtors_run); }

static int bx_cxa_thread_atexit_impl(void (*fn)(void *), void *obj, void *dso) {
    (void)dso;
    pthread_once(&g_tls_dtor_once, tls_dtor_key_init);
    TlsDtor *d = malloc(sizeof *d);
    d->fn = fn;
    d->obj = obj;
    d->next = pthread_getspecific(g_tls_dtor_key);
    pthread_setspecific(g_tls_dtor_key, d);
    return 0;
}

const SymEntry g_bionic_pthread_syms[] = {
    SYM_AS("pthread_mutexattr_init", bx_mutexattr_init), SYM_AS("pthread_mutexattr_destroy", bx_mutexattr_destroy),
    SYM_AS("pthread_mutexattr_settype", bx_mutexattr_settype),
    SYM_AS("pthread_mutex_init", bx_mutex_init), SYM_AS("pthread_mutex_destroy", bx_mutex_destroy),
    SYM_AS("pthread_mutex_lock", bx_mutex_lock), SYM_AS("pthread_mutex_trylock", bx_mutex_trylock),
    SYM_AS("pthread_mutex_unlock", bx_mutex_unlock),
    SYM_AS("pthread_cond_init", bx_cond_init), SYM_AS("pthread_cond_destroy", bx_cond_destroy),
    SYM_AS("pthread_cond_signal", bx_cond_signal), SYM_AS("pthread_cond_broadcast", bx_cond_broadcast),
    SYM_AS("pthread_cond_wait", bx_cond_wait), SYM_AS("pthread_cond_timedwait", bx_cond_timedwait),
    SYM_AS("pthread_rwlock_init", bx_rwlock_init), SYM_AS("pthread_rwlock_destroy", bx_rwlock_destroy),
    SYM_AS("pthread_rwlock_rdlock", bx_rwlock_rdlock), SYM_AS("pthread_rwlock_wrlock", bx_rwlock_wrlock),
    SYM_AS("pthread_rwlock_unlock", bx_rwlock_unlock),
    SYM_AS("pthread_once", bx_once),
    SYM_AS("pthread_attr_init", bx_attr_init), SYM_AS("pthread_attr_destroy", bx_attr_destroy),
    SYM_AS("pthread_attr_setdetachstate", bx_attr_setdetachstate),
    SYM_AS("pthread_attr_setschedpolicy", bx_attr_setschedpolicy),
    SYM_AS("pthread_attr_setschedparam", bx_attr_setschedparam),
    SYM_AS("pthread_create", bx_create), SYM_AS("pthread_join", bx_join), SYM_AS("pthread_detach", bx_detach),
    SYM_AS("pthread_equal", bx_equal), SYM_AS("pthread_self", bionic_thread_self), SYM_AS("pthread_exit", bx_exit),
    SYM_AS("pthread_kill", bx_kill),
    SYM_AS("pthread_key_create", bx_key_create), SYM_AS("pthread_key_delete", bx_key_delete),
    SYM_AS("pthread_getspecific", bx_getspecific), SYM_AS("pthread_setspecific", bx_setspecific),
    SYM_AS("sched_get_priority_min", bx_sched_get_priority_min), SYM(sched_yield),
    SYM_AS("__cxa_thread_atexit_impl", bx_cxa_thread_atexit_impl),
    SYM_END
};
