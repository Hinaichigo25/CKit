#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckjob.h"
#include "ckthread.h"
#include "cktime.h"

#include <stdatomic.h>
#include <string.h>

typedef struct {
    int steps;        /* how many to do */
    double each;      /* seconds a step takes */
    int fail_at;      /* 0: never */
    atomic_int did;   /* steps done */
    atomic_int *order, mine; /* the line test: which turn this one got */
    atomic_int *together, *most; /* how many run at this moment, and the most that ever did */
} work;
static bool steps(ck_job *j, void *ctx) {
    work *w = ctx;
    if (w->order) w->mine = atomic_fetch_add(w->order, 1) + 1;
    if (w->together) {
        int now = atomic_fetch_add(w->together, 1) + 1, most = atomic_load(w->most);
        while (now > most && !atomic_compare_exchange_weak(w->most, &most, now)) {}
    }
    bool ok = true;
    for (int i = 0; ok && i < w->steps; i++) {
        if (!ck_job_go(j)) break;
        ck_job_progress(j, i, w->steps);
        ck_job_status(j, "Step %d of %d", i + 1, w->steps);
        if (w->each > 0) ck_sleep(w->each);
        if (w->fail_at == i + 1) ok = ck_fail("Step %d went wrong", i + 1);
        else atomic_fetch_add(&w->did, 1);
    }
    if (ok && atomic_load(&w->did) == w->steps) ck_job_progress(j, w->steps, w->steps);
    if (w->together) atomic_fetch_sub(w->together, 1);
    return ok;
}
static bool many_calls(ck_job *j, void *ctx) {
    int64_t *n = ctx;
    for (int64_t i = 0; i < *n && ck_job_go(j); i++) ck_job_progress(j, (double)i, (double)*n);
    return true;
}
static void until(ck_job *j, bool (*is)(ck_job_state)) {
    for (double t0 = ck_seconds(); !is(ck_job_look(j)) && ck_seconds() - t0 < 5;) ck_sleep(0.002);
}
static bool is_running(ck_job_state s) { return s.running && s.done >= 1; }
static bool is_paused(ck_job_state s) { return s.paused; }

CTEST_SUITE("jobs") {
    char text[CK_JOB_TEXT];
    CTEST("work that runs through: progress, status, and the end") {
        work w = {.steps = 20, .each = 0.005};
        ck_job *j = ck_job_start("Import", steps, &w, NULL);
        CHECK_EQ_STR(ck_job_name(j), "Import");
        until(j, is_running);
        ck_job_state s = ck_job_look(j);
        CHECK(s.running && !s.waiting && !s.ended && !s.paused && s.all == 20 && s.part > 0 && s.part < 1 && s.seconds > 0 && s.left == -1);
        CHECK(ck_starts(s.status, "Step ") && ck_ends(s.status, " of 20") && !ck_job_error(j)[0]);
        CHECK(ck_ends(ck_job_text(j, text), "%"));
        CHECK(!ck_job_wait(j, 0));
        CHECK(ck_job_wait(j, CK_FOREVER));
        s = ck_job_look(j);
        CHECK(s.ended && !s.running && !s.failed && !s.cancelled && s.part == 1 && s.done == 20 && s.left == -1 && s.seconds >= 0.09 && w.did == 20);
        CHECK(ck_starts(ck_job_text(j, text), "Done in ") && (ck_ends(text, " ms") || ck_ends(text, " s"))); /* 100 ms, more on a busy PC */
        double took = s.seconds;
        ck_sleep(0.03);
        CHECK(ck_job_look(j).seconds == took); /* the clock stopped with the work */
        ck_job_free(j);
        ck_job_free(NULL);
    }
    CTEST("work that fails keeps its reason") {
        work w = {.steps = 10, .fail_at = 4};
        ck_job *j = ck_job_start(NULL, steps, &w, NULL);
        CHECK(ck_job_wait(j, 5));
        ck_job_state s = ck_job_look(j);
        CHECK(s.ended && s.failed && !s.cancelled && w.did == 3 && s.part < 1);
        CHECK_EQ_STR(ck_job_error(j), "Step 4 went wrong");
        CHECK_EQ_STR(ck_job_text(j, text), "Failed");
        CHECK_EQ_STR(ck_job_name(j), "");
        ck_job_free(j);
    }
    CTEST("pause holds the work and its clock; cancel ends it, also while paused") {
        work w = {.steps = 100000, .each = 0.001};
        ck_job *j = ck_job_start("Scan", steps, &w, NULL);
        until(j, is_running);
        ck_job_pause(j, true);
        until(j, is_paused);
        ck_job_state s = ck_job_look(j);
        CHECK(s.paused && s.running);
        int did = w.did;
        double worked = s.seconds;
        ck_sleep(0.05);
        CHECK(w.did == did && ck_job_look(j).seconds == worked);
        CHECK(ck_starts(ck_job_text(j, text), "Paused at "));
        ck_job_pause(j, false);
        for (double t0 = ck_seconds(); w.did == did && ck_seconds() - t0 < 5;) ck_sleep(0.002);
        CHECK(w.did > did && !ck_job_look(j).paused);
        ck_job_pause(j, true);
        until(j, is_paused);
        ck_job_cancel(j);
        CHECK(ck_job_wait(j, 5));
        s = ck_job_look(j);
        CHECK(s.ended && s.cancelled && !s.failed && !s.paused && w.did < 100000 && !ck_job_error(j)[0]);
        CHECK_EQ_STR(ck_job_text(j, text), "Cancelled");
        ck_job_cancel(j), ck_job_pause(j, false); /* nothing left to do, and no harm */
        ck_job_free(j);

        work w2 = {.steps = 100000, .each = 0.001}; /* freeing one that runs stops it */
        j = ck_job_start("Scan", steps, &w2, NULL);
        until(j, is_running);
        double t0 = ck_seconds();
        ck_job_free(j);
        CHECK(ck_seconds() - t0 < 1 && w2.did < 100000);
    }
    CTEST("how long is left comes from the speed so far") {
        work w = {.steps = 40, .each = 0.05};
        ck_job *j = ck_job_start("Slow", steps, &w, NULL);
        until(j, is_running);
        ck_sleep(1.2);
        ck_job_state s = ck_job_look(j);
#if defined(__CYGWIN__) || defined(__APPLE__)
        CHECK(s.left > 0.2 && s.left < 4.0); /* Cygwin tick quantization / macOS VM timer coalescing */
#else
        CHECK(s.left > 0.3 && s.left < 1.5); /* about 0.8 s */
#endif
        CHECK(strstr(ck_job_text(j, text), "%, ") && ck_ends(text, " left"));
        ck_job_free(j);
    }
    CTEST("telling progress costs next to nothing") {
        int64_t n = 20000000;
        double t0 = ck_seconds();
        ck_job *j = ck_job_start("Fast", many_calls, &n, NULL);
        CHECK(ck_job_wait(j, 60));
        double took = ck_seconds() - t0;
        printf("  %.1f ns for each go and progress\n", took / (double)n * 1e9);
        CHECK(took < 5);
        ck_job_free(j);
    }
    CTEST("a line runs its jobs one at a time, in order; one that waits can be cancelled") {
        ck_jobs *q = ck_jobs_open(0);
        atomic_int order = 0, together = 0, most = 0;
        work w[5];
        ck_job *j[5];
        for (int i = 0; i < 5; i++) {
            w[i] = (work){.steps = 3, .each = 0.01, .order = &order, .together = &together, .most = &most};
            j[i] = ck_job_start("In line", steps, &w[i], q);
        }
        ck_job_state s = ck_job_look(j[4]);
        CHECK(s.waiting && !s.running && !s.ended && s.seconds == 0);
        CHECK_EQ_STR(ck_job_text(j[4], text), "Waiting");
        CHECK(ck_jobs_waiting(q) >= 3);
        ck_job_cancel(j[3]);
        s = ck_job_look(j[3]);
        CHECK(s.ended && s.cancelled && ck_job_wait(j[3], 0));
        CHECK(!ck_jobs_wait(q, 0));
        CHECK(ck_jobs_wait(q, CK_FOREVER) && ck_jobs_waiting(q) == 0 && ck_jobs_running(q) == 0);
        CHECK(w[0].mine == 1 && w[1].mine == 2 && w[2].mine == 3 && w[3].mine == 0 && w[4].mine == 4 && most == 1);
        CHECK(w[3].did == 0 && w[4].did == 3 && ck_job_look(j[4]).ended);
        for (int i = 0; i < 5; i++) ck_job_free(j[i]);
        ck_jobs_close(q);
        ck_jobs_close(NULL);
    }
    CTEST("a line for three, and closing one that is busy") {
        ck_jobs *q = ck_jobs_open(3);
        atomic_int together = 0, most = 0;
        work w[9];
        ck_job *j[9];
        for (int i = 0; i < 9; i++) {
            w[i] = (work){.steps = 5, .each = 0.01, .together = &together, .most = &most};
            j[i] = ck_job_start("Three", steps, &w[i], q);
        }
        CHECK(ck_jobs_wait(q, 10) && most == 3);
        for (int i = 0; i < 9; i++) {
            CHECK(w[i].did == 5);
            ck_job_free(j[i]);
        }

        for (int i = 0; i < 9; i++) {
            w[i] = (work){.steps = 100000, .each = 0.001};
            j[i] = ck_job_start("Long", steps, &w[i], q);
        }
        until(j[0], is_running);
        double t0 = ck_seconds();
        ck_jobs_close(q); /* cancels the three that run and the six that wait */
        CHECK(ck_seconds() - t0 < 1);
        int cancelled = 0, started = 0;
        for (int i = 0; i < 9; i++) {
            ck_job_state s = ck_job_look(j[i]);
            cancelled += s.ended && s.cancelled, started += w[i].did > 0;
            ck_job_free(j[i]); /* after the line is gone */
        }
        CHECK_EQ_INT(cancelled, 9);
        CHECK(started <= 3);
    }
}
CTEST_MAIN()
