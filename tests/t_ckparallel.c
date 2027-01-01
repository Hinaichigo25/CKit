#include "ctest.h"
#include "ckparallel.h"
#include "cktime.h"
#include "base.h"

#include <stdatomic.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

enum { MOST = 100000 };
static atomic_int hits[MOST];
static atomic_size_t largest, calls, running, most_running;
static atomic_int outside;

static void count(void *ctx, size_t from, size_t to) {
    size_t n = *(size_t *)ctx, old = atomic_load(&largest);
    if (from >= to || to > n) atomic_fetch_add(&outside, 1);
    while (to - from > old && !atomic_compare_exchange_weak(&largest, &old, to - from)) {}
    atomic_fetch_add(&calls, 1);
    for (size_t i = from; i < to; i++) atomic_fetch_add(&hits[i], 1);
}

static bool each_once(size_t n) {
    bool ok = atomic_exchange(&outside, 0) == 0;
    for (size_t i = 0; i < MOST; i++) ok &= atomic_exchange(&hits[i], 0) == (i < n);
    return ok;
}

static void nested(void *ctx, size_t from, size_t to) {
    (void)ctx;
#ifdef _WIN32
    DWORD me = GetCurrentThreadId();
#else
    pthread_t me = pthread_self();
#endif
    for (size_t i = from; i < to; i++) {
        size_t n = 100;
        ck_parallel(n, 1, count, &n);
#ifdef _WIN32
        if (GetCurrentThreadId() != me) atomic_fetch_add(&outside, 1);
#else
        if (!pthread_equal(pthread_self(), me)) atomic_fetch_add(&outside, 1);
#endif
    }
}

static void maths(void *ctx, size_t from, size_t to) {
    for (size_t i = from; i < to; i++) ((double *)ctx)[i] = exp((double)i / 997) + log((double)i + 0.3) + pow((double)i, 0.37);
}
static void maths_one(void *ctx, size_t i) { maths(ctx, i, i + 1); }

static void waits(void *ctx, size_t i) {
    (void)ctx;
    size_t now = atomic_fetch_add(&running, 1) + 1, old = atomic_load(&most_running);
    while (now > old && !atomic_compare_exchange_weak(&most_running, &old, now)) {}
    atomic_fetch_add(&hits[i], 1);
    ck_sleep(0.02);
    atomic_fetch_sub(&running, 1);
}

static void hit(void *ctx, size_t i) { (void)ctx, atomic_fetch_add(&hits[i], 1); }

CTEST_SUITE("parallel") {
    CTEST("every item exactly once, in pieces no larger than asked") {
        static const size_t sizes[] = {0, 1, 2, 15, 16, 17, 100, 127, 128, 129, 1000, 4097, MOST}, pieces[] = {0, 1, 3, 64, 1000, (size_t)-1};
        for (size_t s = 0; s < sizeof sizes / sizeof *sizes; s++)
            for (size_t p = 0; p < sizeof pieces / sizeof *pieces; p++) {
                size_t n = sizes[s];
                atomic_store(&largest, 0);
                ck_parallel(n, pieces[p], count, &n);
                CHECK(each_once(n));
                CHECK(!pieces[p] || atomic_load(&largest) <= pieces[p]);
            }
    }
    CTEST("many short ones in a row") {
        size_t n = 40;
        int wrong = 0;
        for (int i = 0; i < 20000; i++) ck_parallel(n, 1, count, &n);
        for (size_t i = 0; i < n; i++) wrong += atomic_exchange(&hits[i], 0) != 20000;
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("one inside another stays on its thread") {
        atomic_store(&calls, 0);
        ck_parallel(500, 1, nested, NULL);
        int wrong = atomic_exchange(&outside, 0);
        for (size_t i = 0; i < 100; i++) wrong += atomic_exchange(&hits[i], 0) != 500;
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(atomic_load(&calls), 500); /* each inner one ran as a single piece */
        size_t n = 1000; /* and the next one on its own is split again */
        atomic_store(&calls, 0);
        ck_parallel(n, 1, count, &n);
        CHECK(each_once(n) && (ck_cores() == 1 || atomic_load(&calls) == 1000));
    }
    CTEST("the same digits on every thread") {
        static double one[MOST], many[MOST], each[MOST];
        maths(one, 0, MOST);
        ck_parallel(MOST, 50, maths, many);
        ck_each(MOST, 8, maths_one, each);
        CHECK(memcmp(one, many, sizeof one) == 0);
        CHECK(memcmp(one, each, sizeof one) == 0);
    }
}

static atomic_int busy[1024], clashes;
static void range_by_worker(void *ctx, size_t from, size_t to) {
    size_t w = ck_worker(), most = ctx ? (size_t)ctx : ck_cores();
    if (w >= most || w >= 1024 || atomic_fetch_add(&busy[w], 1)) atomic_fetch_add(&clashes, 1);
    for (volatile size_t i = from; i < to; i++) {}
    if (w < 1024) atomic_fetch_sub(&busy[w], 1);
}
static void inner(void *ctx, size_t from, size_t to) { (void)ctx, (void)from, (void)to; }
static void by_worker(void *ctx, size_t i) {
    size_t w = ck_worker();
    range_by_worker(ctx, 0, 1000);
    ck_parallel(100, 1, inner, NULL); /* another call inside: it has numbers of its own */
    if (ck_worker() != w || i > 200) atomic_fetch_add(&clashes, 1);
}
CTEST_SUITE("each") {
    CTEST("every job once, for any number of threads") {
        static const size_t threads[] = {0, 1, 2, 7, 100, 5000};
        for (size_t n = 0; n < 300; n += 1 + n / 3)
            for (size_t t = 0; t < sizeof threads / sizeof *threads; t++) {
                ck_each(n, threads[t], hit, NULL);
                CHECK(each_once(n));
            }
    }
    CTEST("that many at a time, and never more") {
        ck_each(300, 20, waits, NULL);
        CHECK(each_once(300));
        CHECK_EQ_INT(atomic_load(&most_running), 20);
        CHECK_EQ_INT(atomic_load(&running), 0);
    }
    CTEST("which worker it is") {
        ck_each(200, 7, by_worker, (void *)7);
        ck_parallel(100000, 10, range_by_worker, NULL);
        ck_parallel(5, 10, range_by_worker, NULL);
        CHECK_EQ_INT(atomic_load(&clashes), 0);
        CHECK_EQ_INT(ck_worker(), 0);
    }
}

CTEST_MAIN()
