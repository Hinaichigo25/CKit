/* ckwatch.h - noticing what changes in a folder, as it happens. Part of ckit::base.

       ck_watch *w = ck_watch_open("D:\\Music", &(ck_watch_how){.deep = true});
       ...
       ck_change c;
       while (ck_watch_next(w, &c, 0)) {                     every frame; 0 never waits
           if (c.kind == CK_WATCH_LOST) scan_again();
           else printf("%d %s\n", c.kind, c.path);
       }
       ck_watch_close(w);

   Windows tells, so nothing is scanned and nothing costs time while nothing happens. A program without a window gives
   ck_watch_next a time to wait instead of 0, or CK_FOREVER (ckthread.h).

   Each file settles on its own, so a program that saves two files one after the other gives two changes, a moment apart.
   To do the work once for both, wait a little for each further change instead of not at all:

       while (ck_watch_next(w, &c, CK_FOREVER)) {
           do note(&c); while (ck_watch_next(w, &c, 0.05));   0.05: more than the time between the two saves
           work_once();
       }

   Programs save in several steps: they write a temporary file and rename it, or write in pieces. Told as it comes,
   one save would be five changes, some for files that are gone again. So changes to one file are gathered until it
   has been left alone for a moment (how.settle), and come out as what they amount to: "changed". */
#ifndef CKIT_CKWATCH_H
#define CKIT_CKWATCH_H

#include "base.h"

typedef enum {
    CK_ADDED = 1,  /* it is new there */
    CK_CHANGED,    /* what is in it changed, or it was replaced by another of the same name */
    CK_REMOVED,
    CK_MOVED,      /* it has another name or place inside the watched folder; from is what it was */
    CK_WATCH_LOST, /* more happened at once than could be told, or the folder itself is gone: look at it afresh */
} ck_change_kind;
typedef struct {
    ck_change_kind kind;
    const char *path; /* the full path, as the folder was given plus what is below it; "" for CK_WATCH_LOST */
    const char *from; /* for CK_MOVED: the full path it had; else "" */
    bool folder;      /* it is a folder. Not known, and false, for what was removed */
} ck_change;
typedef struct {
    bool deep;     /* also what is in the folders inside it, however far down */
    double settle; /* seconds a file must have been left alone before its change is told; 0 for 0.25, below 0 for none */
} ck_watch_how;

typedef struct ck_watch ck_watch;
ck_watch *ck_watch_open(const char *folder, const ck_watch_how *how); /* NULL with ck_error() set if it can't be watched */
/* The next change, waiting up to that long for one. c's texts are good until the next call for this watch.
   One watch is for one thread at a time. */
bool ck_watch_next(ck_watch *w, ck_change *c, double seconds);
bool ck_watch_ok(const ck_watch *w); /* false once the folder is gone or can no longer be watched: close it */
void ck_watch_close(ck_watch *w);    /* nothing happens for NULL */

#endif
