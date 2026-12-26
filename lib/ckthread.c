#include "ckthread.h"

#include <process.h>
#include <stdlib.h>
#include <string.h>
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
static unsigned short x87_get(void) {
    unsigned short w;
    __asm__ volatile("fnstcw %0" : "=m"(w));
    return w;
}
static void x87_set(unsigned short w) { __asm__ volatile("fldcw %0" : : "m"(w)); }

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
    free(q->v);
    *q = (ck_queue){.max = q->max};
}
