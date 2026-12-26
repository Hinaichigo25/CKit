/* cksay.h - numbers the way people read them: "1.2 MB", "2 h 5 min", "3 days ago", "1,234,567". Part of ckit::base.

       char s[CK_SAY];
       ck_addf(&line, "%s, changed %s", ck_say_size(size, s), ck_say_ago(changed, ck_now(), t));

   Each writes into the buffer it is given and returns it, so it can stand inside a call. English, with a point for
   decimals and commas between thousands. Nothing here fails: what is not a number comes out as "?". */
#ifndef CKIT_CKSAY_H
#define CKIT_CKSAY_H

#include "base.h"

enum { CK_SAY = 48 }; /* room for anything here */

/* "0 bytes", "1 byte", "999 bytes", "1.00 KB", "12.3 MB", "123 GB": three digits that count, and 1024 to the next
   unit, as Explorer shows sizes. */
const char *ck_say_size(int64_t bytes, char out[CK_SAY]);
const char *ck_say_speed(double bytes_a_second, char out[CK_SAY]); /* "1.20 MB/s" */

const char *ck_say_count(int64_t n, char out[CK_SAY]);              /* "1,234,567", "-12" */
const char *ck_say_number(double v, int places, char out[CK_SAY]);  /* "1,234.50" for 2 places; at most 9 */
/* "1 file", "1,200 files", "no files" for 0: ck_say_things(n, "file", "files", out). */
const char *ck_say_things(int64_t n, const char *one, const char *many, char out[CK_SAY]);
/* How far along: "0%", "<1%" once anything is done, "42%", "99%" until all of it is, "100%". */
const char *ck_say_percent(double done, double all, char out[CK_SAY]);

/* How long something takes or took: "250 ms", "2.5 s", "42 s", "2 min 5 s", "2 h 5 min", "3 d 4 h". */
const char *ck_say_duration(double seconds, char out[CK_SAY]);
/* How long ago `then` was, seen from `now` (both as ck_now gives them): "just now", "5 minutes ago", "1 hour ago",
   "yesterday", "3 days ago", "2 weeks ago", "5 months ago", "2 years ago", and ahead of now "in 5 minutes", "tomorrow",
   "in 3 days". Under 24 hours it is always hours; from there on days are counted on this PC's calendar. */
const char *ck_say_ago(int64_t then, int64_t now, char out[CK_SAY]);
/* The same moment for a narrow column: "now", "5 min", "3 h", "1 d", "3 d", "2 wk", "5 mo", "2 y", and ahead of now with
   a + in front: "+5 min". */
const char *ck_say_ago_short(int64_t then, int64_t now, char out[CK_SAY]);
/* For what has a day and no time, both counted as ck_day (cktime.h) does: "today", "yesterday", "3 days ago",
   "2 weeks ago", "tomorrow", "in 3 days". */
const char *ck_say_day_ago(int64_t day, int64_t today, char out[CK_SAY]);

#endif
