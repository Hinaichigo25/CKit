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
#include "ckparallel.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>

#ifdef _WIN32
#include <process.h>
#include <windows.h>
#else
#include <pthread.h>
#include <unistd.h>
#endif

#include "base.h"

static _Thread_local bool inside;
static _Thread_local size_t worker;

size_t ck_worker(void) { return worker; }

typedef struct {
    size_t n, piece;
    void (*range)(void *ctx, size_t from, size_t to);
    void (*one)(void *ctx, size_t i);
    void *ctx;
    atomic_size_t next, workers;
    unsigned short x87;
} job;

/* MinGW's exp, log and others compute on the x87, which the main thread runs at 64-bit precision and other threads
   at 53: without the caller's setting, the last digits would depend on which thread did the work. */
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

size_t ck_cores(void) {
#ifdef _WIN32
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return n ? n : 1;
#else
    long n = sysconf(_SC_NPROCESSORS_ONLN);
    return n > 0 ? (size_t)n : 1;
#endif
}

static void take_pieces(job *j) {
    inside = true;
    size_t was = worker;
    worker = atomic_fetch_add(&j->workers, 1);
    for (size_t from; (from = atomic_fetch_add(&j->next, j->piece)) < j->n;)
        j->range(j->ctx, from, j->n - from < j->piece ? j->n : from + j->piece);
    worker = was, inside = false;
}

#ifdef _WIN32
static void CALLBACK on_pool(PTP_CALLBACK_INSTANCE inst, void *arg, PTP_WORK work) {
    (void)inst, (void)work;
    unsigned short own = x87_get();
    x87_set(((job *)arg)->x87);
    take_pieces(arg);
    x87_set(own);
}

void ck_parallel(size_t n, size_t piece, void (*fn)(void *, size_t, size_t), void *ctx) {
    if (!n) return;
    size_t threads = ck_cores();
    if (!piece) piece = n / (threads * 8) + 1;
    if (inside || threads < 2 || n <= piece) {
        size_t was = worker;
        worker = 0; /* alone here, so the first */
        fn(ctx, 0, n);
        worker = was;
        return;
    }
    job j = {.n = n, .piece = piece, .range = fn, .ctx = ctx, .x87 = x87_get()};
    size_t pieces = (n - 1) / piece + 1;
    PTP_WORK work = CreateThreadpoolWork(on_pool, &j, NULL);
    for (size_t i = 1; work && i < threads && i < pieces; i++) SubmitThreadpoolWork(work);
    take_pieces(&j); /* works along, so it finishes even if Windows has no thread to give */
    if (work) {
        WaitForThreadpoolWorkCallbacks(work, TRUE); /* those that never started have nothing left to do */
        CloseThreadpoolWork(work);
    }
}

static unsigned __stdcall take_jobs(void *arg) {
    job *j = arg;
    x87_set(j->x87);
    size_t was = worker;
    worker = atomic_fetch_add(&j->workers, 1);
    for (size_t i; (i = atomic_fetch_add(&j->next, 1)) < j->n;) j->one(j->ctx, i);
    worker = was;
    return 0;
}

void ck_each(size_t n, size_t threads, void (*fn)(void *, size_t), void *ctx) {
    if (threads > n) threads = n;
    job j = {.n = n, .one = fn, .ctx = ctx, .x87 = x87_get()};
    uintptr_t *t = threads > 1 ? ck_calloc(threads, sizeof *t) : NULL;
    for (size_t i = 1; i < threads; i++) t[i] = _beginthreadex(NULL, 0, take_jobs, &j, 0, NULL);
    take_jobs(&j);
    for (size_t i = 1; i < threads; i++) {
        if (!t[i]) continue;
        WaitForSingleObject((HANDLE)t[i], INFINITE);
        CloseHandle((HANDLE)t[i]);
    }
    free(t);
}
#else
/* Reusable worker pool so thousands of short ck_parallel calls pay no thread creation overhead. */
static pthread_mutex_t pool_run_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t pool_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t pool_wake = PTHREAD_COND_INITIALIZER;
static pthread_cond_t pool_done = PTHREAD_COND_INITIALIZER;
static pthread_once_t pool_once = PTHREAD_ONCE_INIT;
static job *pool_job;
static uint64_t pool_gen;
static size_t pool_to_claim, pool_active, pool_size;

static void *pool_worker(void *arg) {
    (void)arg;
    uint64_t seen = 0;
    for (;;) {
        pthread_mutex_lock(&pool_lock);
        while (pool_gen == seen) pthread_cond_wait(&pool_wake, &pool_lock);
        seen = pool_gen;
        job *mine = NULL;
        if (pool_job && pool_to_claim > 0) {
            pool_to_claim--;
            pool_active++;
            mine = pool_job;
        }
        pthread_mutex_unlock(&pool_lock);
        if (!mine) continue;
        unsigned short own = x87_get();
        x87_set(mine->x87);
        take_pieces(mine);
        x87_set(own);
        pthread_mutex_lock(&pool_lock);
        if (--pool_active == 0 && !pool_job) pthread_cond_signal(&pool_done);
        pthread_mutex_unlock(&pool_lock);
    }
    return NULL;
}

static void pool_init(void) {
    size_t n = ck_cores();
    if (n < 2) return;
    pthread_attr_t attr;
    bool has_attr = pthread_attr_init(&attr) == 0;
    if (has_attr) {
        pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
#ifdef __APPLE__
        pthread_attr_setstacksize(&attr, 1u << 20);
#endif
    }
    for (size_t i = 1; i < n; i++) {
        pthread_t th;
        if (pthread_create(&th, has_attr ? &attr : NULL, pool_worker, NULL) == 0) pool_size++;
    }
    if (has_attr) pthread_attr_destroy(&attr);
}

void ck_parallel(size_t n, size_t piece, void (*fn)(void *, size_t, size_t), void *ctx) {
    if (!n) return;
    size_t threads = ck_cores();
    if (!piece) piece = n / (threads * 8) + 1;
    if (inside || threads < 2 || n <= piece || pthread_mutex_trylock(&pool_run_lock) != 0) {
        size_t was = worker;
        worker = 0; /* alone here, so the first */
        fn(ctx, 0, n);
        worker = was;
        return;
    }
    pthread_once(&pool_once, pool_init);
    job j = {.n = n, .piece = piece, .range = fn, .ctx = ctx, .x87 = x87_get()};
    size_t pieces = (n - 1) / piece + 1;
    size_t helpers = (threads < pieces ? threads : pieces) - 1;
    if (helpers > pool_size) helpers = pool_size;
    if (helpers > 0) {
        pthread_mutex_lock(&pool_lock);
        pool_job = &j;
        pool_to_claim = helpers;
        pool_gen++;
        pthread_cond_broadcast(&pool_wake);
        pthread_mutex_unlock(&pool_lock);
    }
    take_pieces(&j);
    if (helpers > 0) {
        pthread_mutex_lock(&pool_lock);
        pool_job = NULL;
        pool_to_claim = 0;
        while (pool_active > 0) pthread_cond_wait(&pool_done, &pool_lock);
        pthread_mutex_unlock(&pool_lock);
    }
    pthread_mutex_unlock(&pool_run_lock);
}

static void *take_jobs(void *arg) {
    job *j = arg;
    x87_set(j->x87);
    size_t was = worker;
    worker = atomic_fetch_add(&j->workers, 1);
    for (size_t i; (i = atomic_fetch_add(&j->next, 1)) < j->n;) j->one(j->ctx, i);
    worker = was;
    return NULL;
}

void ck_each(size_t n, size_t threads, void (*fn)(void *, size_t), void *ctx) {
    if (threads > n) threads = n;
    job j = {.n = n, .one = fn, .ctx = ctx, .x87 = x87_get()};
    pthread_t *t = threads > 1 ? ck_calloc(threads, sizeof *t) : NULL;
    bool *started = threads > 1 ? ck_calloc(threads, sizeof *started) : NULL;
    pthread_attr_t attr;
    bool has_attr = threads > 1 && pthread_attr_init(&attr) == 0;
#ifdef __APPLE__
    if (has_attr) pthread_attr_setstacksize(&attr, 1u << 20);
#endif
    for (size_t i = 1; i < threads; i++) started[i] = pthread_create(&t[i], has_attr ? &attr : NULL, take_jobs, &j) == 0;
    if (has_attr) pthread_attr_destroy(&attr);
    take_jobs(&j);
    for (size_t i = 1; i < threads; i++)
        if (started[i]) pthread_join(t[i], NULL);
    free(t), free(started);
}
#endif
