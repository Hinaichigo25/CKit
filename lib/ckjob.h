/* ckjob.h - long work in the background, with progress, a status line, pause and cancel. Part of ckit::base.

       static bool import(ck_job *j, void *ctx) {                      runs on a thread of its own
           for (size_t i = 0; i < n; i++) {
               if (!ck_job_go(j)) return true;                         cancelled: stop here
               ck_job_progress(j, (double)i, (double)n);
               ...                                                     return ck_fail(...) when it can't go on
           }
           return true;
       }

       ck_job *j = ck_job_start("Import", import, &what, NULL);        returns at once
       ...
       ck_job_state s = ck_job_look(j);                                every frame, for a progress bar
       label(ck_job_text(j, text));                                    "42%, 1 min 20 s left", "Done in 31 s"
       if (s.ended) { if (s.failed) show(ck_job_error(j)); ck_job_free(j); }

   The window never waits and the work never touches the window: all that passes between them is what is here.
   What ctx points to belongs to the work until the job has ended. */
#ifndef CKIT_CKJOB_H
#define CKIT_CKJOB_H

#include "base.h"

typedef struct ck_job ck_job;
typedef struct ck_jobs ck_jobs;
/* The work. False: it failed, and ck_error() says why. A cancelled job just returns; what it returns then is not looked at. */
typedef bool (*ck_job_fn)(ck_job *j, void *ctx);

/* ---- For the work itself. All of these are cheap enough to call for every item, however many there are. ---- */

/* Ask often. False: it was cancelled, stop as soon as that is safe. While the job is paused this waits. */
bool ck_job_go(ck_job *j);
/* How far along: done of all, in whatever is counted (files, bytes). all of 0 or less: not known how much there is. */
void ck_job_progress(ck_job *j, double done, double all);
/* What it is doing right now, as printf: ck_job_status(j, "Reading %s", name). */
void ck_job_status(ck_job *j, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));

/* ---- For whoever started it ---- */

/* Starts work on a thread of its own, or, given a line, when its turn there comes. name is for ck_job_name. */
ck_job *ck_job_start(const char *name, ck_job_fn work, void *ctx, ck_jobs *line);

typedef struct {
    bool waiting, running, paused, ended; /* waiting: for its turn in a line. Exactly one of waiting, running, ended is true */
    bool failed, cancelled;               /* how it ended; neither: it did its work */
    double done, all;                     /* as the work last said */
    double part;                          /* done / all, from 0 to 1; -1 while not known */
    double seconds;                       /* that it has worked, without the time it waited or was paused */
    double left;                          /* seconds it will still take at the speed so far; -1 while not known */
    char status[200];                     /* what the work last said it is doing; "" if nothing */
} ck_job_state;
ck_job_state ck_job_look(ck_job *j);

enum { CK_JOB_TEXT = 96 };
/* Its state in a few words, for a label: "Waiting", "Paused at 42%", "42%, 1 min 20 s left", "Working, 12 s",
   "Done in 31 s", "Cancelled", "Failed". Returns out. */
const char *ck_job_text(ck_job *j, char out[CK_JOB_TEXT]);
const char *ck_job_name(ck_job *j);
const char *ck_job_error(ck_job *j); /* why it failed; "" if it did not, or has not ended */
/* Asks it to stop: the work's next ck_job_go returns false. One that still waits in a line never starts. */
void ck_job_cancel(ck_job *j);
void ck_job_pause(ck_job *j, bool on); /* the work's next ck_job_go waits until this is taken back, or it is cancelled */
bool ck_job_wait(ck_job *j, double seconds); /* true once it has ended; CK_FOREVER (ckthread.h) waits for that */
/* Cancels it if it has not ended, waits for the work to return, and frees it. Nothing happens for NULL. */
void ck_job_free(ck_job *j);

/* ---- A line: jobs that must not run all at once (they write the same file, or would fight for the graphics card)
   start in the order they were added, at most `at_once` at a time. ---- */

ck_jobs *ck_jobs_open(int at_once);  /* 0 or less: 1 */
size_t ck_jobs_waiting(ck_jobs *q);  /* that have not started */
size_t ck_jobs_running(ck_jobs *q);
bool ck_jobs_wait(ck_jobs *q, double seconds); /* true once none waits or runs */
/* Cancels what waits or runs, waits for the work to return, and frees the line. The jobs are still freed one by one. */
void ck_jobs_close(ck_jobs *q);

#endif
