#include "ckparallel.h"

#include <process.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <windows.h>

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
static unsigned short x87_get(void) {
    unsigned short w;
    __asm__ volatile("fnstcw %0" : "=m"(w));
    return w;
}
static void x87_set(unsigned short w) { __asm__ volatile("fldcw %0" : : "m"(w)); }

size_t ck_cores(void) {
    DWORD n = GetActiveProcessorCount(ALL_PROCESSOR_GROUPS);
    return n ? n : 1;
}

static void take_pieces(job *j) {
    inside = true;
    size_t was = worker;
    worker = atomic_fetch_add(&j->workers, 1);
    for (size_t from; (from = atomic_fetch_add(&j->next, j->piece)) < j->n;)
        j->range(j->ctx, from, j->n - from < j->piece ? j->n : from + j->piece);
    worker = was, inside = false;
}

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
