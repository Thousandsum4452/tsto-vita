// The Vita's limit on kernel objects, for the bench. An app gets 2048 there in all (semaphores, mutexes, conditions,
// callbacks and more), and every new one after that is refused; Linux has no such limit, so a game that needs too many
// runs well here and fails on the console, as 0.2.4 did.
// This file counts what the threads library on the Vita (pthread-embedded) would have made for the app's own calls:
// run.sh links these in place of the calls. When there are too many, the shader compiler of bench/gpu gives nothing back.
#include "objects.h"
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>

enum { MUTEX = 1, CONDITION = 5, RWLOCK = 7, THREAD = 3 };                  // what each costs there
static int g_now = OBJECTS_OTHERS, g_most;

static void count(int n) {
    int now = __atomic_add_fetch(&g_now, n, __ATOMIC_RELAXED);
    if (now <= g_most) return;
    if (now > OBJECTS_LIMIT && g_most <= OBJECTS_LIMIT) { printf("[bench] PROBLEM: more than %d kernel objects, the Vita refuses the next\n", OBJECTS_LIMIT); fflush(stdout); }
    g_most = now;
}
int bench_objects(void) { return __atomic_load_n(&g_now, __ATOMIC_RELAXED); }
int bench_objects_most(void) { return g_most; }

#define WRAP(name, cost, params, args) \
    int __real_##name params; int __wrap_##name params; \
    int __wrap_##name params { count(cost); return __real_##name args; }
WRAP(pthread_mutex_init, MUTEX, (pthread_mutex_t *m, const pthread_mutexattr_t *a), (m, a))
WRAP(pthread_mutex_destroy, -MUTEX, (pthread_mutex_t *m), (m))
WRAP(pthread_cond_init, CONDITION, (pthread_cond_t *c, const pthread_condattr_t *a), (c, a))
WRAP(pthread_cond_destroy, -CONDITION, (pthread_cond_t *c), (c))
WRAP(pthread_rwlock_init, RWLOCK, (pthread_rwlock_t *l, const pthread_rwlockattr_t *a), (l, a))
WRAP(pthread_rwlock_destroy, -RWLOCK, (pthread_rwlock_t *l), (l))

// A thread counts until it has ended; the app only makes threads whose objects go back then (libc_pthread.c)
typedef struct { void *(*fn)(void *); void *arg; } Start;
static void *thread(void *u) {
    Start s = *(Start *)u;
    free(u);
    void *r = s.fn(s.arg);
    count(-THREAD);
    return r;
}
int __real_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg);
int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*fn)(void *), void *arg) {
    Start *s = malloc(sizeof *s);
    *s = (Start){ fn, arg };
    count(THREAD);
    int r = __real_pthread_create(t, a, thread, s);
    if (r) { free(s); count(-THREAD); }
    return r;
}
