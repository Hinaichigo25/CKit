/* ckjob.c - see ckjob.h. */
#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "ckjob.h"

#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cksay.h"
#include "ckthread.h"
#include "cktime.h"

enum { WAITING, RUNNING, ENDED };
enum { CANCEL = 1, PAUSE = 2 }; /* bits of ck_job.asked */

struct ck_job {
    char *name;
    ck_job_fn work;
    void *ctx;
    ck_jobs *line;
    ck_thread *thread; /* its own, when it is in no line */
    /* What the work writes for every item goes without a lock: one whole number each, which a thread sees old or new
       but never half. The numbers hold the bits of a double. */
    atomic_uint_fast64_t done, all;
    atomic_uint asked;
    ck_lock lock; /* for everything below */
    ck_signal changed;
    int state;
    bool failed, cancelled;
    double started, worked, paused_at; /* worked: seconds before the last pause; paused_at: 0 unless the work waits in a pause */
    char status[200];
    char *error;
};
struct ck_jobs {
    ck_lock lock;
    ck_signal changed;
    ck_job **v; /* those that wait, oldest first */
    size_t n, cap;
    ck_job **active; /* those that run; at_once of room */
    size_t running;
    bool closing;
    ck_thread **threads;
    int at_once;
};

static uint64_t bits(double d) {
    uint64_t b;
    memcpy(&b, &d, sizeof b);
    return b;
}
static double number(uint64_t b) {
    double d;
    memcpy(&d, &b, sizeof d);
    return d;
}

bool ck_job_go(ck_job *j) {
    unsigned asked = atomic_load_explicit(&j->asked, memory_order_relaxed);
    if (!asked) return true; /* nearly always */
    if (asked & CANCEL) return false;
    ck_lock_take(&j->lock);
    j->paused_at = ck_seconds();
    j->worked += j->paused_at - j->started;
    ck_wake(&j->changed);
    while ((asked = atomic_load_explicit(&j->asked, memory_order_acquire)) == PAUSE) ck_wait(&j->changed, &j->lock, CK_FOREVER);
    j->started = ck_seconds(), j->paused_at = 0;
    ck_lock_give(&j->lock);
    return !(asked & CANCEL);
}
void ck_job_progress(ck_job *j, double done, double all) {
    atomic_store_explicit(&j->done, bits(done), memory_order_relaxed);
    atomic_store_explicit(&j->all, bits(all), memory_order_relaxed);
}
void ck_job_status(ck_job *j, const char *fmt, ...) {
    char all[3 * sizeof j->status], text[sizeof j->status];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(all, sizeof all, fmt, ap);
    va_end(ap);
    ck_copy(text, sizeof text, all); /* cut between characters, if it must be cut */
    ck_lock_take(&j->lock);
    memcpy(j->status, text, sizeof text);
    ck_lock_give(&j->lock);
}

/* Runs the work on the calling thread, unless it was cancelled while it waited. */
static void run(ck_job *j, ck_jobs *q) {
    ck_lock_take(&j->lock);
    bool go = !(atomic_load_explicit(&j->asked, memory_order_acquire) & CANCEL) && j->state == WAITING;
    if (go) j->state = RUNNING, j->started = ck_seconds();
    ck_lock_give(&j->lock);
    bool ok = !go || j->work(j, j->ctx);
    char *error = ok ? NULL : ck_strdup(ck_error());
    if (q) { /* the line forgets it before it can end: once it has ended, its owner may free it */
        ck_lock_take(&q->lock);
        for (size_t i = 0; i < q->running; i++)
            if (q->active[i] == j) q->active[i] = q->active[--q->running];
        ck_lock_give(&q->lock);
    }
    ck_lock_take(&j->lock);
    if (j->state == RUNNING) j->worked += ck_seconds() - j->started;
    j->cancelled = (atomic_load_explicit(&j->asked, memory_order_acquire) & CANCEL) != 0; /* asked to stop: whatever it returned then */
    j->failed = !ok && !j->cancelled;
    if (j->failed) j->error = error;
    else free(error);
    j->state = ENDED;
    ck_wake(&j->changed); /* inside the lock: after it, the job is no longer this thread's to touch */
    ck_lock_give(&j->lock);
}
static void own_thread(void *ctx) { run(ctx, NULL); }
static void line_thread(void *ctx) {
    ck_jobs *q = ctx;
    ck_lock_take(&q->lock);
    for (;;) {
        while (!q->n && !q->closing) ck_wait(&q->changed, &q->lock, CK_FOREVER);
        if (!q->n) break;
        ck_job *j = q->v[0];
        memmove(q->v, q->v + 1, --q->n * sizeof *q->v);
        q->active[q->running++] = j;
        ck_lock_give(&q->lock);
        run(j, q); /* j may be freed by its owner from here on */
        ck_lock_take(&q->lock);
        ck_wake(&q->changed);
    }
    ck_lock_give(&q->lock);
}

ck_job *ck_job_start(const char *name, ck_job_fn work, void *ctx, ck_jobs *line) {
    ck_job *j = ck_calloc(1, sizeof *j);
    j->name = ck_strdup(name ? name : ""), j->work = work, j->ctx = ctx, j->line = line;
    if (!line) j->thread = ck_thread_start(own_thread, j, 0);
    else {
        ck_lock_take(&line->lock);
        CK_PUSH(line->v, line->n, line->cap, j);
        ck_lock_give(&line->lock);
        ck_wake_one(&line->changed);
    }
    return j;
}
ck_job_state ck_job_look(ck_job *j) {
    ck_job_state s = {.done = number(atomic_load_explicit(&j->done, memory_order_relaxed)), .all = number(atomic_load_explicit(&j->all, memory_order_relaxed))};
    ck_lock_take(&j->lock);
    s.waiting = j->state == WAITING, s.running = j->state == RUNNING, s.ended = j->state == ENDED;
    s.paused = s.running && j->paused_at != 0;
    s.failed = j->failed, s.cancelled = j->cancelled;
    s.seconds = j->worked + (s.running && !s.paused ? ck_seconds() - j->started : 0);
    memcpy(s.status, j->status, sizeof s.status);
    ck_lock_give(&j->lock);
    s.part = s.all > 0 && s.done == s.done ? (s.done <= 0 ? 0 : s.done >= s.all ? 1 : s.done / s.all) : -1;
    if (s.ended && !s.failed && !s.cancelled && s.all > 0) s.part = 1;
    /* at the speed so far. Before a second has passed, or with nothing done, that speed says nothing yet */
    s.left = s.running && s.part > 0 && s.seconds >= 1 ? s.seconds * (1 - s.part) / s.part : -1;
    return s;
}
const char *ck_job_text(ck_job *j, char out[CK_JOB_TEXT]) {
    ck_job_state s = ck_job_look(j);
    char a[CK_SAY], b[CK_SAY];
    if (s.waiting) ck_copy(out, CK_JOB_TEXT, "Waiting");
    else if (s.cancelled) ck_copy(out, CK_JOB_TEXT, "Cancelled");
    else if (s.failed) ck_copy(out, CK_JOB_TEXT, "Failed");
    else if (s.ended) ck_fmt(out, CK_JOB_TEXT, "Done in %s", ck_say_duration(s.seconds < 1 ? s.seconds : (double)(int64_t)(s.seconds + 0.5), a));
    else if (s.paused && s.part >= 0) ck_fmt(out, CK_JOB_TEXT, "Paused at %s", ck_say_percent(s.part, 1, a));
    else if (s.paused) ck_copy(out, CK_JOB_TEXT, "Paused");
    else if (s.left >= 0) ck_fmt(out, CK_JOB_TEXT, "%s, %s left", ck_say_percent(s.part, 1, a), ck_say_duration(s.left < 1 ? 1 : (double)(int64_t)(s.left + 0.5), b));
    else if (s.part >= 0) ck_copy(out, CK_JOB_TEXT, ck_say_percent(s.part, 1, a));
    else ck_fmt(out, CK_JOB_TEXT, "Working, %s", ck_say_duration((double)(int64_t)s.seconds, a));
    return out;
}
const char *ck_job_name(ck_job *j) { return j->name; }
const char *ck_job_error(ck_job *j) {
    ck_lock_take(&j->lock);
    const char *e = j->error ? j->error : ""; /* set once, when it ended */
    ck_lock_give(&j->lock);
    return e;
}
void ck_job_cancel(ck_job *j) {
    ck_lock_take(&j->lock);
    ck_jobs *q = j->state == WAITING ? j->line : NULL; /* a line may be gone once all its jobs have ended */
    ck_lock_give(&j->lock);
    bool waited = false;
    if (q) { /* one that still waits leaves the line at once, rather than when its turn comes */
        ck_lock_take(&q->lock);
        for (size_t i = 0; i < q->n && !waited; i++)
            if (q->v[i] == j) memmove(q->v + i, q->v + i + 1, (--q->n - i) * sizeof *q->v), waited = true;
        ck_lock_give(&q->lock);
        if (waited) ck_wake(&q->changed);
    }
    atomic_fetch_or(&j->asked, CANCEL);
    ck_lock_take(&j->lock);
    if (waited) j->state = ENDED, j->cancelled = true;
    ck_wake(&j->changed);
    ck_lock_give(&j->lock);
}
void ck_job_pause(ck_job *j, bool on) {
    if (on) atomic_fetch_or(&j->asked, PAUSE);
    else atomic_fetch_and(&j->asked, ~(unsigned)PAUSE);
    ck_lock_take(&j->lock), ck_lock_give(&j->lock); /* so the wake can't fall between the work's look and its wait */
    ck_wake(&j->changed);
}
bool ck_job_wait(ck_job *j, double seconds) {
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    ck_lock_take(&j->lock);
    while (j->state != ENDED) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&j->changed, &j->lock, left);
    }
    bool ended = j->state == ENDED;
    ck_lock_give(&j->lock);
    return ended;
}
void ck_job_free(ck_job *j) {
    if (!j) return;
    ck_job_cancel(j);
    ck_job_wait(j, CK_FOREVER);
    ck_thread_join(j->thread);
    if (j->line) { /* its thread there may still be inside run()'s last lines, which use the job's lock */
        ck_lock_take(&j->lock), ck_lock_give(&j->lock);
    }
    free(j->name), free(j->error), free(j);
}

ck_jobs *ck_jobs_open(int at_once) {
    ck_jobs *q = ck_calloc(1, sizeof *q);
    q->at_once = at_once > 0 ? at_once : 1;
    q->threads = ck_calloc((size_t)q->at_once, sizeof *q->threads);
    q->active = ck_calloc((size_t)q->at_once, sizeof *q->active);
    for (int i = 0; i < q->at_once; i++) q->threads[i] = ck_thread_start(line_thread, q, 0);
    return q;
}
size_t ck_jobs_waiting(ck_jobs *q) {
    ck_lock_take(&q->lock);
    size_t n = q->n;
    ck_lock_give(&q->lock);
    return n;
}
size_t ck_jobs_running(ck_jobs *q) {
    ck_lock_take(&q->lock);
    size_t n = q->running;
    ck_lock_give(&q->lock);
    return n;
}
bool ck_jobs_wait(ck_jobs *q, double seconds) {
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    ck_lock_take(&q->lock);
    while (q->n || q->running) {
        double left = seconds < 0 ? CK_FOREVER : until - ck_seconds();
        if (seconds >= 0 && left <= 0) break;
        ck_wait(&q->changed, &q->lock, left);
    }
    bool idle = !q->n && !q->running;
    ck_lock_give(&q->lock);
    return idle;
}
void ck_jobs_close(ck_jobs *q) {
    if (!q) return;
    for (;;) { /* those that wait: each cancel takes one out of the line */
        ck_lock_take(&q->lock);
        ck_job *j = q->n ? q->v[q->n - 1] : NULL;
        ck_lock_give(&q->lock);
        if (!j) break;
        ck_job_cancel(j);
    }
    ck_lock_take(&q->lock);
    q->closing = true;
    for (size_t i = 0; i < q->running; i++) { /* those that run: they can't end, and so can't be freed, while this lock is held */
        ck_job *j = q->active[i];
        atomic_fetch_or(&j->asked, CANCEL);
        ck_lock_take(&j->lock), ck_wake(&j->changed), ck_lock_give(&j->lock);
    }
    ck_lock_give(&q->lock);
    ck_wake(&q->changed);
    for (int i = 0; i < q->at_once; i++) ck_thread_join(q->threads[i]);
    free(q->threads), free(q->active), free(q->v), free(q);
}
