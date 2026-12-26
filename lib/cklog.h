/* cklog.h - one log for the whole program, from any thread. Part of ckit::base.

       if (!ck_log_open("D:\\App\\app.log")) show(ck_error());
       ck_log(CK_INFO, "read %zu files", n);        2026-12-07 21:03:04,123 INFO  read 12 files

   Each line is with Windows before ck_log returns, so the last one before a crash is in the file. At 2 MB the file
   becomes app.log.1, the one before app.log.2, and .3 is the oldest kept: 8 MB at most. One running program per file. */
#ifndef CKIT_CKLOG_H
#define CKIT_CKLOG_H

#include "base.h"

typedef enum { CK_DEBUG, CK_INFO, CK_WARN, CK_ERROR } ck_level;

bool ck_log_open(const char *path); /* its folder must exist. While no file is open, lines only go to stderr */
void ck_log_close(void);
void ck_log_level(ck_level least);  /* leave out everything below this; CK_INFO to begin with */
void ck_log_stderr(bool on);        /* a copy there, without the time; on to begin with */
/* Keeps ck_error and GetLastError as they were, so it can be called before looking at them. */
void ck_log(ck_level level, const char *fmt, ...) __attribute__((format(gnu_printf, 2, 3)));

#endif
