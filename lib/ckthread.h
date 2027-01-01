/* ckthread.h - threads that run on, locks, waiting for another thread, and a queue between threads. Part of ckit::base.
   For work that splits into equal pieces and ends, ckparallel.h is simpler.

       static void load(void *ctx) { ... }

       ck_thread *t = ck_thread_start(load, &job, 0);
       ...
       ck_thread_join(t);                            waits until load returns

   A lock and a signal start as {0} and need no freeing. A lock must not be taken twice by the same thread: that waits
   forever. Take it once, in the outermost function. */
#ifndef CKIT_CKTHREAD_H
#define CKIT_CKTHREAD_H

#include "base.h"
#ifndef _WIN32
#include <pthread.h>
#endif

#define CK_FOREVER (-1.0) /* for every "seconds" here: wait as long as it takes */

/* ---- Threads ---- */

typedef struct ck_thread ck_thread;
/* stack: bytes for its local variables; 0 for the usual megabyte. It computes with the caller's precision, so maths
   gives the same last digits as on the thread that started it. */
ck_thread *ck_thread_start(void (*fn)(void *ctx), void *ctx, size_t stack);
bool ck_thread_done(ck_thread *t, double seconds); /* waits up to that long for fn to return; 0 only asks */
void ck_thread_join(ck_thread *t);                 /* waits for it, then frees t. Nothing happens for NULL */

/* ---- Locks ---- */

#ifdef _WIN32
typedef struct {
    void *p;
} ck_lock;
#else
typedef struct {
    pthread_mutex_t m;
    int init;
} ck_lock;
#endif
void ck_lock_take(ck_lock *l);
bool ck_lock_try(ck_lock *l); /* false if another thread has it, without waiting */
void ck_lock_give(ck_lock *l);

/* ---- Waiting until another thread says something changed.

       ck_lock_take(&lock);                          the waiting thread
       while (!ready) ck_wait(&changed, &lock, CK_FOREVER);
       ck_lock_give(&lock);

       ck_lock_take(&lock), ready = true, ck_lock_give(&lock);       the other one
       ck_wake(&changed);

   ck_wait gives the lock up while it waits and has it again when it returns. It can return without a wake, so always
   ask in a loop whether what you wait for is there. ---- */

#ifdef _WIN32
typedef struct {
    void *p;
} ck_signal;
#else
typedef struct {
    pthread_cond_t c;
    int init;
} ck_signal;
#endif
bool ck_wait(ck_signal *s, ck_lock *l, double seconds); /* false if the time ran out */
void ck_wake(ck_signal *s);     /* every thread that waits */
void ck_wake_one(ck_signal *s); /* only one of them */

/* ---- A queue: some threads put pointers in, others take them out, in the same order. Starts as {0}, or as {.max = 8}
   to make ck_queue_put wait while 8 are inside, so a fast producer cannot fill the memory. ---- */

typedef struct {
    size_t max;
    ck_lock lock;
    ck_signal more, room;
    void **v;
    size_t n, cap, head;
    bool closed;
} ck_queue;

bool ck_queue_put(ck_queue *q, void *item);       /* item must not be NULL. False once the queue is closed */
/* The oldest item, waiting for one up to that long. NULL if the time ran out, or the queue is closed and empty. */
void *ck_queue_take(ck_queue *q, double seconds);
void ck_queue_close(ck_queue *q);                 /* no more come: takers get what is left, then NULL */
size_t ck_queue_count(ck_queue *q);
/* Frees the queue's own memory, not what is still inside: take that out first. Only when no thread uses it any more. */
void ck_queue_free(ck_queue *q);

#endif
