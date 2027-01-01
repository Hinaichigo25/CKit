#ifndef _WIN32
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#endif
#include "ckthread.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>

_Static_assert(sizeof(ck_lock) == sizeof(SRWLOCK) && sizeof(ck_signal) == sizeof(CONDITION_VARIABLE), "a lock and a signal are one pointer each");

/* Rounded up, so a wait never ends before its time. */
static DWORD ms_of(double seconds) {
    if (seconds < 0) return INFINITE;
    double ms = seconds * 1000;
    return ms >= 4e9 ? 0xFFFFFFFEu : (DWORD)ms + ((double)(DWORD)ms < ms);
}

/* ---------------------------------------------------------------- threads */

struct ck_thread {
    HANDLE h;
    void (*fn)(void *ctx);
    void *ctx;
    unsigned short x87;
};

/* MinGW's exp, log and others compute on the x87, which the main thread runs at 64-bit precision and new threads at 53. */
#if defined(__x86_64__) || defined(__i386__)
static unsigned short x87_get(void) {
    unsigned short w;
    __asm__ volatile("fnstcw %0" : "=m"(w));
    return w;
}
static void x87_set(unsigned short w) { __asm__ volatile("fldcw %0" : : "m"(w)); }
#else
static unsigned short x87_get(void) { return 0; }
static void x87_set(unsigned short w) { (void)w; }
#endif

static unsigned __stdcall run(void *arg) {
    ck_thread *t = arg;
    x87_set(t->x87);
    t->fn(t->ctx);
    return 0;
}

ck_thread *ck_thread_start(void (*fn)(void *ctx), void *ctx, size_t stack) {
    ck_thread *t = ck_alloc(sizeof *t);
    *t = (ck_thread){.fn = fn, .ctx = ctx, .x87 = x87_get()};
    t->h = (HANDLE)_beginthreadex(NULL, stack > 0xFFFFFFFFu ? 0xFFFFFFFFu : (unsigned)stack, run, t, STACK_SIZE_PARAM_IS_A_RESERVATION, NULL);
    if (!t->h) {
        fprintf(stderr, "could not start a thread (%s)\n", strerror(errno));
        abort(); /* like running out of memory */
    }
    return t;
}

bool ck_thread_done(ck_thread *t, double seconds) { return WaitForSingleObject(t->h, ms_of(seconds)) == WAIT_OBJECT_0; }

void ck_thread_join(ck_thread *t) {
    if (!t) return;
    WaitForSingleObject(t->h, INFINITE);
    CloseHandle(t->h);
    free(t);
}

/* ---------------------------------------------------------------- locks and signals */

void ck_lock_take(ck_lock *l) { AcquireSRWLockExclusive((SRWLOCK *)l); }
bool ck_lock_try(ck_lock *l) { return TryAcquireSRWLockExclusive((SRWLOCK *)l); }
void ck_lock_give(ck_lock *l) { ReleaseSRWLockExclusive((SRWLOCK *)l); }

bool ck_wait(ck_signal *s, ck_lock *l, double seconds) { return SleepConditionVariableSRW((CONDITION_VARIABLE *)s, (SRWLOCK *)l, ms_of(seconds), 0); }
void ck_wake(ck_signal *s) { WakeAllConditionVariable((CONDITION_VARIABLE *)s); }
void ck_wake_one(ck_signal *s) { WakeConditionVariable((CONDITION_VARIABLE *)s); }
#else
#include <limits.h>
#include <sched.h>
#include <time.h>
#include <unistd.h>

#if defined(__x86_64__) || defined(__i386__)
static unsigned short x87_get(void) {
    unsigned short w;
    __asm__ volatile("fnstcw %0" : "=m"(w));
    return w;
}
static void x87_set(unsigned short w) { __asm__ volatile("fldcw %0" : : "m"(w)); }
#else
static unsigned short x87_get(void) { return 0; }
static void x87_set(unsigned short w) { (void)w; }
#endif

/* Zero-initialized locks and signals initialize lazily on first use so {0} works on macOS, Linux, and BSD alike. */
static void ensure_lock(ck_lock *l) {
    if (__atomic_load_n(&l->init, __ATOMIC_ACQUIRE) == 2) return;
    int zero = 0;
    if (__atomic_compare_exchange_n(&l->init, &zero, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        pthread_mutex_init(&l->m, NULL);
        __atomic_store_n(&l->init, 2, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&l->init, __ATOMIC_ACQUIRE) != 2) sched_yield();
    }
}

/* init == 2: realtime/relative condvar, init == 3: CLOCK_MONOTONIC condvar. */
static int ensure_signal(ck_signal *s) {
    int st = __atomic_load_n(&s->init, __ATOMIC_ACQUIRE);
    if (st >= 2) return st;
    int zero = 0;
    if (__atomic_compare_exchange_n(&s->init, &zero, 1, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        int kind = 2;
#if !defined(__APPLE__) && defined(CLOCK_MONOTONIC)
        pthread_condattr_t attr;
        if (pthread_condattr_init(&attr) == 0) {
            if (pthread_condattr_setclock(&attr, CLOCK_MONOTONIC) == 0 && pthread_cond_init(&s->c, &attr) == 0) kind = 3;
            pthread_condattr_destroy(&attr);
        }
#endif
        if (kind == 2) pthread_cond_init(&s->c, NULL);
        __atomic_store_n(&s->init, kind, __ATOMIC_RELEASE);
        return kind;
    }
    while ((st = __atomic_load_n(&s->init, __ATOMIC_ACQUIRE)) < 2) sched_yield();
    return st;
}

static void destroy_lock(ck_lock *l) {
    if (__atomic_load_n(&l->init, __ATOMIC_ACQUIRE) == 2) pthread_mutex_destroy(&l->m);
}
static void destroy_signal(ck_signal *s) {
    if (__atomic_load_n(&s->init, __ATOMIC_ACQUIRE) >= 2) pthread_cond_destroy(&s->c);
}

/* ---------------------------------------------------------------- locks and signals */

void ck_lock_take(ck_lock *l) {
    ensure_lock(l);
    pthread_mutex_lock(&l->m);
}
bool ck_lock_try(ck_lock *l) {
    ensure_lock(l);
    return pthread_mutex_trylock(&l->m) == 0;
}
void ck_lock_give(ck_lock *l) {
    ensure_lock(l);
    pthread_mutex_unlock(&l->m);
}

bool ck_wait(ck_signal *s, ck_lock *l, double seconds) {
    int kind = ensure_signal(s);
    ensure_lock(l);
    if (seconds < 0) return pthread_cond_wait(&s->c, &l->m) == 0;
    if (seconds == 0) return false;
    if (seconds > 1e7) seconds = 1e7;
    time_t sec = (time_t)seconds;
    long nsec = (long)((seconds - (double)sec) * 1e9) + 1;
    if (nsec >= 1000000000L) sec++, nsec -= 1000000000L;
#ifdef __APPLE__
    (void)kind;
    struct timespec rel = {.tv_sec = sec, .tv_nsec = nsec};
    return pthread_cond_timedwait_relative_np(&s->c, &l->m, &rel) == 0;
#else
    struct timespec ts;
    clock_gettime(kind == 3 ? CLOCK_MONOTONIC : CLOCK_REALTIME, &ts);
    ts.tv_sec += sec;
    ts.tv_nsec += nsec;
    if (ts.tv_nsec >= 1000000000L) ts.tv_sec++, ts.tv_nsec -= 1000000000L;
    return pthread_cond_timedwait(&s->c, &l->m, &ts) == 0;
#endif
}

void ck_wake(ck_signal *s) {
    ensure_signal(s);
    pthread_cond_broadcast(&s->c);
}
void ck_wake_one(ck_signal *s) {
    ensure_signal(s);
    pthread_cond_signal(&s->c);
}

/* ---------------------------------------------------------------- threads */

struct ck_thread {
    pthread_t th;
    void (*fn)(void *ctx);
    void *ctx;
    unsigned short x87;
    ck_lock lock;
    ck_signal sig;
    bool done;
};

static void *run(void *arg) {
    ck_thread *t = arg;
    x87_set(t->x87);
    t->fn(t->ctx);
    ck_lock_take(&t->lock);
    t->done = true;
    ck_wake(&t->sig);
    ck_lock_give(&t->lock);
    return NULL;
}

ck_thread *ck_thread_start(void (*fn)(void *ctx), void *ctx, size_t stack) {
    ck_thread *t = ck_calloc(1, sizeof *t);
    t->fn = fn, t->ctx = ctx, t->x87 = x87_get();
    pthread_attr_t attr;
    bool has_attr = pthread_attr_init(&attr) == 0;
#ifdef __APPLE__
    if (!stack) stack = 1u << 20; /* macOS defaults worker stacks to 512 KB; match Windows' 1 MB */
#endif
    if (has_attr && stack) {
#ifdef PTHREAD_STACK_MIN
        if (stack < (size_t)PTHREAD_STACK_MIN) stack = (size_t)PTHREAD_STACK_MIN;
#endif
        long page = sysconf(_SC_PAGESIZE);
        if (page > 0) stack = (stack + (size_t)page - 1) & ~((size_t)page - 1);
        pthread_attr_setstacksize(&attr, stack);
    }
    int err = pthread_create(&t->th, has_attr ? &attr : NULL, run, t);
    if (has_attr) pthread_attr_destroy(&attr);
    if (err) {
        fprintf(stderr, "could not start a thread (%s)\n", strerror(err));
        abort(); /* like running out of memory */
    }
    return t;
}

bool ck_thread_done(ck_thread *t, double seconds) {
    double until = seconds < 0 ? 0 : ck_seconds() + seconds;
    ck_lock_take(&t->lock);
    while (!t->done) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&t->sig, &t->lock, left);
    }
    bool done = t->done;
    ck_lock_give(&t->lock);
    return done;
}

void ck_thread_join(ck_thread *t) {
    if (!t) return;
    pthread_join(t->th, NULL);
    destroy_signal(&t->sig);
    destroy_lock(&t->lock);
    free(t);
}
#endif

/* ---------------------------------------------------------------- queue */

/* v is a ring: the oldest item is at head, and the items go on from the start once they reach the end. */
static void grow(ck_queue *q) {
    size_t cap = q->cap ? q->cap * 2 : 16;
    void **v = ck_alloc(cap * sizeof *v);
    for (size_t i = 0; i < q->n; i++) v[i] = q->v[(q->head + i) % q->cap];
    free(q->v);
    q->v = v, q->cap = cap, q->head = 0;
}

bool ck_queue_put(ck_queue *q, void *item) {
    ck_lock_take(&q->lock);
    while (q->max && q->n >= q->max && !q->closed) ck_wait(&q->room, &q->lock, CK_FOREVER);
    bool ok = !q->closed;
    if (ok) {
        if (q->n == q->cap) grow(q);
        q->v[(q->head + q->n++) % q->cap] = item;
    }
    ck_lock_give(&q->lock);
    if (ok) ck_wake_one(&q->more);
    return ok;
}

void *ck_queue_take(ck_queue *q, double seconds) {
    double until = seconds < 0 ? 0 : ck_seconds() + seconds;
    void *item = NULL;
    ck_lock_take(&q->lock);
    while (!q->n && !q->closed) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&q->more, &q->lock, left);
    }
    if (q->n) item = q->v[q->head], q->head = (q->head + 1) % q->cap, q->n--;
    ck_lock_give(&q->lock);
    if (item) ck_wake_one(&q->room);
    return item;
}

void ck_queue_close(ck_queue *q) {
    ck_lock_take(&q->lock);
    q->closed = true;
    ck_lock_give(&q->lock);
    ck_wake(&q->more), ck_wake(&q->room);
}

size_t ck_queue_count(ck_queue *q) {
    ck_lock_take(&q->lock);
    size_t n = q->n;
    ck_lock_give(&q->lock);
    return n;
}

void ck_queue_free(ck_queue *q) {
#ifndef _WIN32
    destroy_signal(&q->more);
    destroy_signal(&q->room);
    destroy_lock(&q->lock);
#endif
    free(q->v);
    *q = (ck_queue){.max = q->max};
}
