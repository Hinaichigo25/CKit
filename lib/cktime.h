/* cktime.h - dates, clock times and waiting. Part of ckit::base.

   A day is a whole number: the days since 1970-01-01, which is day 0. Add 7 for a week later, subtract two for the days
   between. A moment is the seconds since the start of that day in UTC, as time(NULL) gives them and files store them.

       int64_t due = ck_day(2026, 12, 22) + 30;
       char text[11];
       ck_date_text(due, text);                     "2027-01-21"

   Years 1 to 9999, in today's calendar all the way back. */
#ifndef CKIT_CKTIME_H
#define CKIT_CKTIME_H

#include "base.h"

/* ---- Days ---- */

int ck_month_days(int year, int month);           /* 28 to 31; 0 if there is no such month */
bool ck_date_ok(int year, int month, int day);
/* The number of a day. What is too large carries over, as do 0 and below: month 13 is January of the next year, and
   day 0 the last day of the month before. */
int64_t ck_day(int year, int month, int day);
void ck_day_date(int64_t day, int *year, int *month, int *mday);
int ck_weekday(int64_t day);                      /* 0 Monday, 1 Tuesday ... 6 Sunday */
int64_t ck_today(void);                           /* on this PC's clock */

/* ---- Moments ---- */

typedef struct {
    int year, month, day, hour, minute, second;
} ck_when;

int64_t ck_now(void);
ck_when ck_utc(int64_t t);
ck_when ck_local(int64_t t);       /* on this PC's clock, with the summer time that applied on that date */
int64_t ck_from_utc(ck_when w);    /* what is too large carries over here too: hour 25 is 1 on the next day */
/* The other way. An hour the clocks skip in spring or show twice in autumn has no single answer: it gives one that is
   at most an hour off. */
int64_t ck_from_local(ck_when w);

/* ---- As text ---- */

void ck_date_text(int64_t day, char out[11]);     /* "2026-12-22" */
void ck_stamp(int64_t t, char out[21]);           /* "2026-12-22T20:05:13Z", always UTC */
/* Only "2026-12-22", with spaces around it at most. Otherwise false with the reason, and *day left alone. */
bool ck_parse_date(const char *s, int64_t *day);
/* A date, and after a T or a space a time, the seconds and their fraction if any, then Z or a distance from UTC:
   "2026-12-22", "2026-12-22 20:05", "2026-12-22T20:05:13.250Z", "2026-12-22T13:05:13-07:00". Text that names no place
   is UTC for ck_parse_stamp and this PC's clock for ck_parse_local. Fractions are dropped. */
bool ck_parse_stamp(const char *s, int64_t *t);
bool ck_parse_local(const char *s, int64_t *t);

/* ---- Waiting ---- */

/* Sleep(1) waits about 15 ms on Windows. This waits what it is asked to, to about a millisecond. */
void ck_sleep(double seconds);

#endif
