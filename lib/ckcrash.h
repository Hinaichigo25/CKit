/* ckcrash.h - when the program crashes, a report is left behind that says where and why. Target ckit::crash.

       ck_crash_watch("D:\\App\\crashes", &(ck_crash_how){.about = "HinaViewer 1.4", .log = log_path});      once, at the start
       ...
       ck_crash_note("reading %s", path);            what it is doing now: the report will say so

   A crash then writes two files into that folder before the program ends:
     crash 2026-12-23 14-05-13.txt   what went wrong and where, what the note said, the stack, and the last lines of the log
     crash 2026-12-23 14-05-13.dmp   the same moment for a debugger (gdb, WinDbg, Visual Studio)
   The text names each place as the program's file plus a number, and as the address to give to
   "addr2line -f -e App.exe <address>", which turns it into a function and a line if the exe was built with -g.

   What counts as a crash: reading or writing memory that is not there, dividing by zero, a stack that ran out, and
   the program giving up by itself (abort, as ck_alloc does when memory runs out, and a failed assert).
   The reports hold file names, the note, log lines and, in the .dmp, pieces of the memory the program was working
   with: treat them as private as the data itself, and ask before they leave the PC. */
#ifndef CKIT_CKCRASH_H
#define CKIT_CKCRASH_H

#include "base.h"

typedef struct {
    const char *about; /* the report's first line: the program's name and version; NULL for the exe's name */
    const char *log;   /* the program's log file (cklog.h): its last lines go into the report; NULL for none */
    int keep;          /* how many reports stay; older ones are removed when the program starts. 0 for 5 */
    bool quiet;        /* end at once after the report, without Windows' own "has stopped working" */
    bool no_dump;      /* only the .txt */
} ck_crash_how;

/* From now on a crash leaves a report in folder, which is made if missing. False with ck_error() set if the folder
   can't be made; the program runs on either way. Calling it again changes where and how. */
bool ck_crash_watch(const char *folder, const ck_crash_how *how);
/* What the program is doing, as printf; up to 500 bytes, the last one counts, "" takes it back. From any thread, and
   cheap enough to call for every file. */
void ck_crash_note(const char *fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
/* The newest report's .txt in folder, to tell the person at the next start, or to show it; NULL if there is none.
   Caller frees. Remove the file (and its .dmp) once it was dealt with, or it is the newest again next time. */
char *ck_crash_newest(const char *folder);

#endif
