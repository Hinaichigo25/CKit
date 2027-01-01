#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#else
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#endif
#include "cktime.h"

#include <string.h>
#include <time.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#endif

/* ---------------------------------------------------------------- days */

static bool leap(int64_t y) { return y % 4 == 0 && (y % 100 != 0 || y % 400 == 0); }

int ck_month_days(int year, int month) {
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 0;
    return days[month - 1] + (month == 2 && leap(year));
}

bool ck_date_ok(int year, int month, int day) { return year >= 1 && year <= 9999 && day >= 1 && day <= ck_month_days(year, month); }

/* Floor division: C rounds toward zero, which is the wrong way for what is before 1970 or before March. */
static int64_t over(int64_t a, int64_t b) { return a / b - (a % b < 0); }

/* Years begin in March here, so the leap day is the last day of one, and the months before it have fixed lengths. */
int64_t ck_day(int year, int month, int day) {
    int64_t m = (int64_t)month - 3, y = year + over(m, 12);
    m -= over(m, 12) * 12; /* 0 March ... 11 February */
    int64_t era = over(y, 400), in_era = y - era * 400;
    return era * 146097 + in_era * 365 + in_era / 4 - in_era / 100 + (153 * m + 2) / 5 + day - 1 - 719468;
}

void ck_day_date(int64_t day, int *year, int *month, int *mday) {
    int64_t z = day + 719468, era = over(z, 146097), d = z - era * 146097; /* d: day in its 400 years */
    int64_t y = (d - d / 1460 + d / 36524 - d / 146096) / 365;              /* year in them */
    int64_t in_year = d - (365 * y + y / 4 - y / 100), m = (5 * in_year + 2) / 153;
    if (mday) *mday = (int)(in_year - (153 * m + 2) / 5 + 1);
    if (month) *month = (int)(m < 10 ? m + 3 : m - 9);
    if (year) *year = (int)(y + era * 400 + (m >= 10));
}

int ck_weekday(int64_t day) { return (int)(day + 3 - over(day + 3, 7) * 7); } /* day 0 was a Thursday */

/* ---------------------------------------------------------------- moments */

#define DAY 86400

int64_t ck_now(void) { return (int64_t)time(NULL); }

ck_when ck_utc(int64_t t) {
    int64_t day = over(t, DAY), s = t - day * DAY;
    ck_when w = {.hour = (int)(s / 3600), .minute = (int)(s / 60 % 60), .second = (int)(s % 60)};
    ck_day_date(day, &w.year, &w.month, &w.day);
    return w;
}

int64_t ck_from_utc(ck_when w) { return ck_day(w.year, w.month, w.day) * DAY + (int64_t)w.hour * 3600 + (int64_t)w.minute * 60 + w.second; }

#ifdef _WIN32
static SYSTEMTIME to_system(ck_when w) {
    return (SYSTEMTIME){.wYear = (WORD)w.year, .wMonth = (WORD)w.month, .wDay = (WORD)w.day, .wHour = (WORD)w.hour, .wMinute = (WORD)w.minute, .wSecond = (WORD)w.second};
}
static ck_when from_system(const SYSTEMTIME *s) {
    return (ck_when){s->wYear, s->wMonth, s->wDay, s->wHour, s->wMinute, s->wSecond};
}
static bool windows_knows(ck_when w) { return w.year >= 1602 && w.year <= 9998; } /* its calendar starts in 1601 */

ck_when ck_local(int64_t t) {
    ck_when w = ck_utc(t);
    SYSTEMTIME in = to_system(w), out;
    return windows_knows(w) && SystemTimeToTzSpecificLocalTimeEx(NULL, &in, &out) ? from_system(&out) : w;
}

int64_t ck_from_local(ck_when w) {
    int64_t t = ck_from_utc(w);
    w = ck_utc(t); /* with everything carried over */
    SYSTEMTIME in = to_system(w), out;
    return windows_knows(w) && TzSpecificLocalTimeToSystemTimeEx(NULL, &in, &out) ? ck_from_utc(from_system(&out)) : t;
}
#else
static bool local_knows(ck_when w) { return w.year >= 1602 && w.year <= 9998; }

ck_when ck_local(int64_t t) {
    ck_when w = ck_utc(t);
    if (!local_knows(w)) return w;
    time_t tt = (time_t)t;
    struct tm tm;
    if ((int64_t)tt != t || !localtime_r(&tt, &tm)) return w;
    return (ck_when){tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec};
}

int64_t ck_from_local(ck_when w) {
    int64_t t = ck_from_utc(w);
    w = ck_utc(t); /* with everything carried over */
    if (!local_knows(w)) return t;
    struct tm tm = {.tm_year = w.year - 1900, .tm_mon = w.month - 1, .tm_mday = w.day, .tm_hour = w.hour, .tm_min = w.minute, .tm_sec = w.second, .tm_isdst = -1};
    time_t res = mktime(&tm);
    if (res == (time_t)-1) {
        struct tm check;
        if (!localtime_r(&res, &check) || check.tm_year + 1900 != w.year || check.tm_mon + 1 != w.month || check.tm_mday != w.day) return t;
    }
    return (int64_t)res;
}
#endif

int64_t ck_today(void) {
    ck_when w = ck_local(ck_now());
    return ck_day(w.year, w.month, w.day);
}

/* ---------------------------------------------------------------- as text */

static void digits(char *out, int v, int n) {
    for (int i = n - 1; i >= 0; i--) out[i] = (char)('0' + v % 10), v /= 10;
}

static void date_into(char *out, int y, int m, int d) {
    if (y < 0) y = 0;
    if (y > 9999) y = 9999;
    digits(out, y, 4), digits(out + 5, m, 2), digits(out + 8, d, 2);
    out[4] = out[7] = '-';
}

void ck_date_text(int64_t day, char out[11]) {
    int y, m, d;
    ck_day_date(day, &y, &m, &d);
    date_into(out, y, m, d);
    out[10] = '\0';
}

void ck_stamp(int64_t t, char out[21]) {
    ck_when w = ck_utc(t);
    date_into(out, w.year, w.month, w.day);
    digits(out + 11, w.hour, 2), digits(out + 14, w.minute, 2), digits(out + 17, w.second, 2);
    out[10] = 'T', out[13] = out[16] = ':', out[19] = 'Z', out[20] = '\0';
}

/* Exactly n digits at *s, moving it past them. */
static bool number(const char **s, int n, int *out) {
    int v = 0;
    for (int i = 0; i < n; i++) {
        if ((*s)[i] < '0' || (*s)[i] > '9') return false;
        v = v * 10 + ((*s)[i] - '0');
    }
    *s += n, *out = v;
    return true;
}
static bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

/* zone: 0 none was named, 1 one was, and *off is how many seconds it is ahead of UTC. */
static bool parse(const char *s, bool with_time, ck_when *w, int *zone, int *off) {
    while (blank(*s)) s++;
    *w = (ck_when){0}, *zone = 0, *off = 0;
    if (!number(&s, 4, &w->year) || *s++ != '-' || !number(&s, 2, &w->month) || *s++ != '-' || !number(&s, 2, &w->day)) return false;
    if (!ck_date_ok(w->year, w->month, w->day)) return false;
    if (with_time && (*s == 'T' || *s == 't' || (*s == ' ' && s[1] >= '0' && s[1] <= '9'))) {
        s++;
        if (!number(&s, 2, &w->hour) || *s++ != ':' || !number(&s, 2, &w->minute) || w->hour > 23 || w->minute > 59) return false;
        if (*s == ':') {
            s++;
            if (!number(&s, 2, &w->second) || w->second > 60) return false; /* 60: a leap second, which becomes the next minute */
            if (*s == '.' || *s == ',') {
                if (s[1] < '0' || s[1] > '9') return false;
                for (s++; *s >= '0' && *s <= '9';) s++;
            }
        }
        if (*s == 'Z' || *s == 'z') *zone = 1, s++;
        else if (*s == '+' || *s == '-') {
            int sign = *s++ == '-' ? -1 : 1, h, m = 0;
            if (!number(&s, 2, &h)) return false;
            if (*s == ':') s++;
            if (*s >= '0' && *s <= '9' && !number(&s, 2, &m)) return false;
            if (h > 23 || m > 59) return false;
            *zone = 1, *off = sign * (h * 3600 + m * 60);
        }
    }
    while (blank(*s)) s++;
    return !*s;
}

bool ck_parse_date(const char *s, int64_t *day) {
    ck_when w;
    int zone, off;
    if (!parse(s, false, &w, &zone, &off)) return ck_fail("\"%s\" is not a date like 2026-12-22", s);
    *day = ck_day(w.year, w.month, w.day);
    return true;
}

static bool parse_moment(const char *s, bool local, int64_t *t) {
    ck_when w;
    int zone, off;
    if (!parse(s, true, &w, &zone, &off)) return ck_fail("\"%s\" is not a time like 2026-12-22T20:05:13Z", s);
    *t = zone || !local ? ck_from_utc(w) - off : ck_from_local(w);
    return true;
}
bool ck_parse_stamp(const char *s, int64_t *t) { return parse_moment(s, false, t); }
bool ck_parse_local(const char *s, int64_t *t) { return parse_moment(s, true, t); }

/* ---------------------------------------------------------------- waiting */

#ifdef _WIN32
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif

void ck_sleep(double seconds) {
    if (!(seconds > 0)) return;
    if (seconds > 4e6) seconds = 4e6; /* 46 days: more than Sleep can count */
    HANDLE timer = CreateWaitableTimerExW(NULL, NULL, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS); /* NULL before Windows 10 1803 */
    LARGE_INTEGER due = {.QuadPart = -(LONGLONG)(seconds * 1e7)}; /* in 100 ns steps, negative for "from now" */
    if (timer && due.QuadPart && SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE)) WaitForSingleObject(timer, INFINITE);
    else Sleep((DWORD)(seconds * 1000 + 0.999));
    if (timer) CloseHandle(timer);
}
#else
void ck_sleep(double seconds) {
    if (!(seconds > 0)) return;
    if (seconds > 4e6) seconds = 4e6;
    time_t sec = (time_t)seconds;
    long nsec = (long)((seconds - (double)sec) * 1e9);
    if (nsec < 0) nsec = 0;
    if (nsec >= 1000000000L) sec++, nsec -= 1000000000L;
    struct timespec req = {.tv_sec = sec, .tv_nsec = nsec}, rem;
    while (nanosleep(&req, &rem) == -1 && errno == EINTR) req = rem;
}
#endif
