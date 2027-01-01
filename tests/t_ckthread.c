#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckthread.h"
#include "cktime.h"

#include <stdatomic.h>

/* ---- threads ---- */
typedef struct { atomic_int steps; unsigned short x87; double wait; char deep; } job;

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

static void work(void *ctx) {
    job *j = ctx;
    ck_sleep(j->wait);
    j->x87 = x87_get();
    atomic_fetch_add(&j->steps, 1);
}
static void deep(void *ctx) { /* three megabytes of local variables: more than a usual thread has */
    job *j = ctx;
    volatile char big[3 << 20];
    for (size_t i = 0; i < sizeof big; i += 4096) big[i] = (char)i;
    j->deep = big[8192] == 0 ? 'y' : 'n';
}

CTEST_SUITE("threads") {
    CTEST("one runs, and join waits for it") {
        job j = {.wait = 0.05};
        ck_thread *t = ck_thread_start(work, &j, 0);
        CHECK(atomic_load(&j.steps) == 0 && !ck_thread_done(t, 0));
        ck_thread_join(t);
        CHECK(atomic_load(&j.steps) == 1);
        ck_thread_join(NULL);
    }
    CTEST("asking whether it is done, with and without waiting") {
        job j = {.wait = 0.15};
        double a = ck_seconds();
        ck_thread *t = ck_thread_start(work, &j, 0);
        CHECK(!ck_thread_done(t, 0) && !ck_thread_done(t, 0.03));
        CHECK(ck_seconds() - a >= 0.029 && ck_seconds() - a < 0.12);
        CHECK(ck_thread_done(t, CK_FOREVER) && ck_thread_done(t, 0) && ck_thread_done(t, 5));
        CHECK(ck_seconds() - a < 1);
        ck_thread_join(t);
    }
#if defined(__x86_64__) || defined(__i386__)
    CTEST("it computes with the precision of the thread that started it") {
        unsigned short mine = x87_get();
        job a = {0}, b = {0};
        x87_set((unsigned short)(mine | 0x0300)); /* 64 bits, as the main thread has */
        ck_thread_join(ck_thread_start(work, &a, 0));
        x87_set((unsigned short)((mine & ~0x0300) | 0x0200)); /* 53 bits */
        ck_thread_join(ck_thread_start(work, &b, 0));
        x87_set(mine);
        CHECK((a.x87 & 0x0300) == 0x0300 && (b.x87 & 0x0300) == 0x0200);
    }
#endif
    CTEST("a larger stack when asked for") {
        job j = {0};
        ck_thread_join(ck_thread_start(deep, &j, 8 << 20));
        CHECK(j.deep == 'y');
    }
}

/* ---- locks and signals ---- */
typedef struct { ck_lock lock; ck_signal changed; long count; int turn, rounds; bool ready; atomic_int awake; } shared;

static void add(void *ctx) {
    shared *s = ctx;
    for (int i = 0; i < 100000; i++) ck_lock_take(&s->lock), s->count++, ck_lock_give(&s->lock);
}
static void pong(void *ctx) { /* takes every odd turn */
    shared *s = ctx;
    ck_lock_take(&s->lock);
    while (s->turn < s->rounds) {
        while (s->turn % 2 == 0 && s->turn < s->rounds) ck_wait(&s->changed, &s->lock, CK_FOREVER);
        if (s->turn < s->rounds) s->turn++, ck_wake(&s->changed);
    }
    ck_lock_give(&s->lock);
}
static void sleeper(void *ctx) {
    shared *s = ctx;
    ck_lock_take(&s->lock);
    while (!s->ready) ck_wait(&s->changed, &s->lock, CK_FOREVER);
    ck_lock_give(&s->lock);
    atomic_fetch_add(&s->awake, 1);
}
static void holder(void *ctx) {
    shared *s = ctx;
    ck_lock_take(&s->lock);
    s->ready = true;
    ck_sleep(0.1);
    ck_lock_give(&s->lock);
}

CTEST_SUITE("locks and signals") {
    CTEST("a lock keeps a count right under eight threads") {
        shared s = {0};
        ck_thread *t[8];
        for (int i = 0; i < 8; i++) t[i] = ck_thread_start(add, &s, 0);
        for (int i = 0; i < 8; i++) ck_thread_join(t[i]);
        CHECK(s.count == 800000);
    }
    CTEST("trying a lock never waits") {
        shared s = {0};
        CHECK(ck_lock_try(&s.lock));
        ck_lock_give(&s.lock);
        ck_thread *t = ck_thread_start(holder, &s, 0);
        while (!ck_thread_done(t, 0) && !(ck_lock_try(&s.lock) ? (ck_lock_give(&s.lock), false) : true)) ck_sleep(0.001);
        double a = ck_seconds();
        bool got = ck_lock_try(&s.lock); /* the other thread has it now */
        CHECK(!got && ck_seconds() - a < 0.05);
        ck_thread_join(t);
        CHECK(ck_lock_try(&s.lock));
        ck_lock_give(&s.lock);
    }
    CTEST("two threads take turns") {
        shared s = {.rounds = 2000};
        ck_thread *t = ck_thread_start(pong, &s, 0);
        ck_lock_take(&s.lock);
        while (s.turn < s.rounds) {
            while (s.turn % 2 == 1) ck_wait(&s.changed, &s.lock, CK_FOREVER);
            if (s.turn < s.rounds) s.turn++, ck_wake(&s.changed);
        }
        ck_lock_give(&s.lock);
        ck_thread_join(t);
        CHECK(s.turn == 2000);
    }
    CTEST("a wait ends when its time runs out, with the lock held again") {
        shared s = {0};
        ck_lock_take(&s.lock);
        double a = ck_seconds();
        bool woken = false;
        while (ck_seconds() - a < 0.08) woken |= ck_wait(&s.changed, &s.lock, 0.08 - (ck_seconds() - a));
        CHECK(!woken && ck_seconds() - a < 0.3);
        CHECK(!ck_wait(&s.changed, &s.lock, 0));
        CHECK(!ck_lock_try(&s.lock) || (ck_lock_give(&s.lock), false)); /* still ours: a second take would not get it */
        ck_lock_give(&s.lock);
    }
    CTEST("wake reaches every waiting thread, wake_one at least one") {
        shared s = {0};
        ck_thread *t[5];
        for (int i = 0; i < 5; i++) t[i] = ck_thread_start(sleeper, &s, 0);
        ck_sleep(0.05);
        CHECK(atomic_load(&s.awake) == 0);
        ck_wake(&s.changed), ck_sleep(0.03); /* a wake without the change wakes nobody for good */
        CHECK(atomic_load(&s.awake) == 0);
        ck_lock_take(&s.lock), s.ready = true, ck_lock_give(&s.lock);
        ck_wake(&s.changed);
        for (int i = 0; i < 5; i++) ck_thread_join(t[i]);
        CHECK(atomic_load(&s.awake) == 5);

        shared one = {0};
        ck_thread *w = ck_thread_start(sleeper, &one, 0);
        ck_sleep(0.03);
        ck_lock_take(&one.lock), one.ready = true, ck_lock_give(&one.lock);
        ck_wake_one(&one.changed);
        ck_thread_join(w);
        CHECK(atomic_load(&one.awake) == 1);
    }
}

/* ---- queue ---- */
typedef struct { ck_queue q; atomic_llong sum; atomic_int taken, order_wrong; int from, count; } line;

static void produce(void *ctx) {
    line *l = ctx;
    for (int i = 0; i < l->count; i++) ck_queue_put(&l->q, (void *)(intptr_t)(l->from + i + 1));
}
static void consume(void *ctx) {
    line *l = ctx;
    for (void *p; (p = ck_queue_take(&l->q, CK_FOREVER));) atomic_fetch_add(&l->sum, (intptr_t)p), atomic_fetch_add(&l->taken, 1);
}

CTEST_SUITE("a queue between threads") {
    CTEST("first in, first out, also after it grew and went around") {
        ck_queue q = {0};
        int wrong = 0;
        intptr_t next = 1, want = 1;
        for (int round = 0; round < 50; round++) {
            for (int i = 0; i < 7 + round; i++) CHECK(ck_queue_put(&q, (void *)next++));
            for (int i = 0; i < 5 + round; i++) wrong += (intptr_t)ck_queue_take(&q, 0) != want++;
        }
        CHECK(ck_queue_count(&q) == 100);
        while (ck_queue_count(&q)) wrong += (intptr_t)ck_queue_take(&q, 0) != want++;
        CHECK(wrong == 0 && want == next);
        CHECK(ck_queue_take(&q, 0) == NULL);
        ck_queue_free(&q);
        CHECK(!q.v && !q.n && !q.cap);
    }
    CTEST("taking waits only as long as it is told") {
        ck_queue q = {0};
        double a = ck_seconds();
        CHECK(ck_queue_take(&q, 0.06) == NULL);
        CHECK(ck_seconds() - a >= 0.059 && ck_seconds() - a < 0.3);
        a = ck_seconds();
        CHECK(ck_queue_take(&q, 0) == NULL && ck_seconds() - a < 0.02);
        ck_queue_free(&q);
    }
    CTEST("four producers and four consumers lose nothing") {
        line l = {.count = 20000};
        ck_thread *in[4], *out[4];
        for (int i = 0; i < 4; i++) out[i] = ck_thread_start(consume, &l, 0);
        for (int i = 0; i < 4; i++) in[i] = ck_thread_start(produce, &l, 0);
        for (int i = 0; i < 4; i++) ck_thread_join(in[i]);
        ck_queue_close(&l.q);
        for (int i = 0; i < 4; i++) ck_thread_join(out[i]);
        CHECK(atomic_load(&l.taken) == 80000 && atomic_load(&l.sum) == 4LL * 20000 * 20001 / 2);
        CHECK(!ck_queue_put(&l.q, &l) && ck_queue_take(&l.q, CK_FOREVER) == NULL); /* closed: neither waits */
        ck_queue_free(&l.q);
    }
    CTEST("a full queue makes the producer wait") {
        line l = {.q = {.max = 3}, .count = 10};
        ck_thread *in = ck_thread_start(produce, &l, 0);
        ck_sleep(0.06);
        CHECK(ck_queue_count(&l.q) == 3 && !ck_thread_done(in, 0));
        int wrong = 0;
        for (intptr_t i = 1; i <= 10; i++) wrong += (intptr_t)ck_queue_take(&l.q, 2) != i;
        CHECK(wrong == 0);
        ck_thread_join(in);
        ck_queue_free(&l.q);
        CHECK(l.q.max == 3);
    }
    CTEST("closing frees a producer that waits, and takers get what is left") {
        line l = {.q = {.max = 2}, .count = 5};
        ck_thread *in = ck_thread_start(produce, &l, 0);
        ck_sleep(0.05);
        ck_queue_close(&l.q);
        ck_thread_join(in); /* would wait forever if closing did not wake it */
        CHECK((intptr_t)ck_queue_take(&l.q, CK_FOREVER) == 1 && (intptr_t)ck_queue_take(&l.q, CK_FOREVER) == 2);
        CHECK(ck_queue_take(&l.q, CK_FOREVER) == NULL);
        ck_queue_free(&l.q);

        line w = {0};
        ck_thread *out = ck_thread_start(consume, &w, 0); /* waits on an empty queue */
        ck_sleep(0.03);
        ck_queue_close(&w.q);
        ck_thread_join(out);
        CHECK(atomic_load(&w.taken) == 0);
        ck_queue_free(&w.q);
    }
}

CTEST_MAIN()
