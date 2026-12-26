/* ckrun.h - running another program to its end, without a console window. Part of ckit::base.

       ck_ran r = {0};
       if (!ck_run(&r, (const char *[]){"ffprobe", "-v", "error", path, NULL}, NULL)) show(ck_error());
       else use(ck_cstr(&r.out));
       ck_ran_free(&r);

   Arguments arrive exactly as given: no shell sees them, so spaces and quotes need no care, and > or | do nothing.
   The program gets only its own input and outputs, and cannot outlive this one, even after a crash: it is ended together
   with everything it started. That also happens when it is done, so nothing it left behind keeps running. */
#ifndef CKIT_CKRUN_H
#define CKIT_CKRUN_H

#include "base.h"

typedef struct {
    const char *folder;     /* where it runs; NULL for the current folder */
    const void *input;      /* what it reads from its input, which is empty otherwise */
    size_t input_len;
    unsigned timeout_ms;    /* ended after this long; 0 for no limit */
    bool errors_in_out;     /* both outputs together in out, in the order they were written */
} ck_run_how;

typedef struct {
    bool started;           /* false if it never ran: not found, not a program, no such folder */
    bool timed_out;         /* it ran, and was stopped for taking too long */
    int code;               /* what it ended with; -1 if it did not get that far, but a program can end with -1 itself */
    ck_text out, err;       /* all it printed, also when ck_run gave false */
} ck_ran;

/* args is the program, its arguments, and NULL. True only if it ran and ended with code 0. Otherwise ck_error says what
   went wrong, with the last line the program printed. For programs that use other codes for "no", look at r->code.
   how may be NULL. r is emptied first. */
bool ck_run(ck_ran *r, const char *const *args, const ck_run_how *how);
void ck_ran_free(ck_ran *r);

/* Where ck_run finds a program: a path as it is, a bare name beside this program and then in PATH, with ".exe" added if
   needed. Never in the current folder, where a downloaded file could pose as it. NULL if there is none; caller frees. */
char *ck_find_program(const char *name);

/* This program's own arguments in UTF-8, the program first and NULL last. One free() for all of it. */
char **ck_args(int *count);

/* ---- Several copies of a program, or several programs, on one PC ---- */

/* True for the first running program that asks under this name, and for it every time; false for every other until that
   one has ended. For "only one copy": the second one says so and leaves. (An app with a hina-imui window uses
   ui_only_copy instead, which also brings the first window forward and hands it a text.) A program can ask about 32
   names of up to 119 bytes. */
bool ck_first_copy(const char *name);

/* A lock that all programs asking for the same name share, for a file two of them might change at once:

       ck_program_lock *l = ck_program_lock_take("Almanac calendar", 10);
       if (!l) return false;                         another program kept it for 10 seconds: ck_error says so
       ... read the file, change it, write it ...
       ck_program_lock_give(l);

   A program that ends or crashes while it has the lock gives it up, and the next one gets it. Give it back on the thread
   that took it. Within one program use ck_lock (ckthread.h): a thread that takes this one twice gets it twice.
   Names count for the user who is logged in, not for the whole PC, and capitals matter. */
typedef struct ck_program_lock ck_program_lock;
ck_program_lock *ck_program_lock_take(const char *name, double seconds); /* seconds: how long to wait; below 0 for as long as it takes */
void ck_program_lock_give(ck_program_lock *l);                           /* nothing happens for NULL */

#endif
