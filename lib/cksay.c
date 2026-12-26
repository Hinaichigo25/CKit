/* cksay.c - see cksay.h. */
#include "cksay.h"

#include "cktime.h"

#include <math.h>
#include <string.h>

static const char *put(char out[CK_SAY], const char *s) {
    ck_copy(out, CK_SAY, s);
    return out;
}
/* digits, a sign before them or not, with a comma before every three from the right */
static void commas(char *to, size_t cap, const char *digits) {
    size_t n = strlen(digits), lead = digits[0] == '-', k = 0;
    for (size_t i = 0; i < n && k + 2 < cap; i++) {
        if (i > lead && (n - i) % 3 == 0) to[k++] = ',';
        to[k++] = digits[i];
    }
    to[k] = 0;
}
const char *ck_say_count(int64_t n, char out[CK_SAY]) {
    char d[24];
    ck_int_text(n, d);
    commas(out, CK_SAY, d);
    return out;
}
const char *ck_say_number(double v, int places, char out[CK_SAY]) {
    if (!isfinite(v) || fabs(v) >= 1e18) return put(out, "?");
    char d[40], whole[40];
    places = places < 0 ? 0 : places > 9 ? 9 : places;
    ck_fixed_text(v, places, d, sizeof d);
    char *point = strchr(d, '.');
    if (point) *point = 0;
    commas(whole, sizeof whole, d);
    if (point) ck_fmt(out, CK_SAY, "%s.%s", whole, point + 1);
    else ck_copy(out, CK_SAY, whole);
    bool zero = !out[strspn(out, "-0.,")]; /* "-0.00" is 0.00 to a reader */
    return zero && out[0] == '-' ? memmove(out, out + 1, strlen(out)) : out;
}
const char *ck_say_things(int64_t n, const char *one, const char *many, char out[CK_SAY]) {
    char c[CK_SAY];
    if (!n) ck_fmt(out, CK_SAY, "no %s", many);
    else ck_fmt(out, CK_SAY, "%s %s", ck_say_count(n, c), n == 1 || n == -1 ? one : many);
    return out;
}
const char *ck_say_percent(double done, double all, char out[CK_SAY]) {
    if (!(all > 0) || done != done) return put(out, "?");
    if (done <= 0) return put(out, "0%");
    if (done >= all) return put(out, "100%");
    double p = done / all * 100;
    if (p < 1) return put(out, "<1%");
    ck_fmt(out, CK_SAY, "%d%%", p > 99 ? 99 : (int)(p + 0.5));
    return out;
}

/* v in the largest unit that leaves at least 1 before the point, with three digits that count */
static void scaled(char out[CK_SAY], double v, const char *first, const char *after) {
    static const char *const units[] = {"KB", "MB", "GB", "TB", "PB", "EB"};
    bool minus = v < 0;
    v = fabs(v);
    if (v < 999.5) {
        ck_fmt(out, CK_SAY, "%s%d %s%s", minus && v >= 0.5 ? "-" : "", (int)(v + 0.5), (int)(v + 0.5) == 1 ? "byte" : first, after);
        return;
    }
    int u = -1;
    do v /= 1024, u++;
    while (v >= 999.5 && u < 5); /* 999.5 would print as 1000: say it in the next unit */
    ck_fmt(out, CK_SAY, "%s%.*f %s%s", minus ? "-" : "", v < 9.995 ? 2 : v < 99.95 ? 1 : 0, v, units[u], after);
}
const char *ck_say_size(int64_t bytes, char out[CK_SAY]) {
    scaled(out, (double)bytes, "bytes", "");
    return out;
}
const char *ck_say_speed(double bytes_a_second, char out[CK_SAY]) {
    if (!isfinite(bytes_a_second)) return put(out, "?");
    scaled(out, bytes_a_second, "bytes", "/s");
    return out;
}

const char *ck_say_duration(double seconds, char out[CK_SAY]) {
    if (!isfinite(seconds)) return put(out, "?");
    const char *minus = seconds < 0 ? "-" : "";
    double s = fabs(seconds);
    if (s < 0.9995) ck_fmt(out, CK_SAY, "%s%d ms", s < 0.0005 ? "" : minus, (int)(s * 1000 + 0.5));
    else if (s < 9.95) ck_fmt(out, CK_SAY, "%s%.1f s", minus, s);
    else if (s < 59.5) ck_fmt(out, CK_SAY, "%s%d s", minus, (int)(s + 0.5));
    else {
        int64_t t = s >= 9e15 ? (int64_t)9e15 : (int64_t)(s + 0.5);
        if (t < 3600) ck_fmt(out, CK_SAY, t % 60 ? "%s%d min %d s" : "%s%d min", minus, (int)(t / 60), (int)(t % 60));
        else if (t < 86400) ck_fmt(out, CK_SAY, t % 3600 / 60 ? "%s%d h %d min" : "%s%d h", minus, (int)(t / 3600), (int)(t % 3600 / 60));
        else {
            char days[CK_SAY];
            ck_say_count(t / 86400, days);
            if (t % 86400 / 3600) ck_fmt(out, CK_SAY, "%s%s d %d h", minus, days, (int)(t % 86400 / 3600));
            else ck_fmt(out, CK_SAY, "%s%s d", minus, days);
        }
    }
    return out;
}

static int64_t local_day(int64_t t) {
    ck_when w = ck_local(t);
    return ck_day(w.year, w.month, w.day);
}
/* A span in the largest unit that fits it */
typedef struct {
    int64_t n;
    const char *one, *many, *brief;
} span;
static span of_days(int64_t days) {
    if (days < 14) return (span){days, "day", "days", "d"};
    if (days < 60) return (span){days / 7, "week", "weeks", "wk"};
    if (days < 730) return (span){(int64_t)((double)days / 30.44), "month", "months", "mo"};
    return (span){(int64_t)((double)days / 365.25), "year", "years", "y"};
}
static span between(int64_t then, int64_t now) {
    bool ahead = then > now;
    int64_t s = ahead ? then - now : now - then;
    if (s < 60) return (span){0, "", "", ""};
    if (s < 3600) return (span){s / 60, "minute", "minutes", "min"};
    if (s < 86400) return (span){s / 3600, "hour", "hours", "h"};
    int64_t days = local_day(ahead ? then : now) - local_day(ahead ? now : then);
    return of_days(days < 1 ? 1 : days);
}
static const char *say_span(span s, bool ahead, char out[CK_SAY]) {
    if (s.n == 1 && s.brief[0] == 'd') return put(out, ahead ? "tomorrow" : "yesterday");
    char c[CK_SAY];
    ck_say_count(s.n, c);
    if (ahead) ck_fmt(out, CK_SAY, "in %s %s", c, s.n == 1 ? s.one : s.many);
    else ck_fmt(out, CK_SAY, "%s %s ago", c, s.n == 1 ? s.one : s.many);
    return out;
}
const char *ck_say_ago(int64_t then, int64_t now, char out[CK_SAY]) {
    span s = between(then, now);
    return s.n ? say_span(s, then > now, out) : put(out, "just now");
}
const char *ck_say_ago_short(int64_t then, int64_t now, char out[CK_SAY]) {
    span s = between(then, now);
    if (!s.n) return put(out, "now");
    char c[CK_SAY];
    ck_fmt(out, CK_SAY, "%s%s %s", then > now ? "+" : "", ck_say_count(s.n, c), s.brief);
    return out;
}
const char *ck_say_day_ago(int64_t day, int64_t today, char out[CK_SAY]) {
    return day == today ? put(out, "today") : say_span(of_days(day > today ? day - today : today - day), day > today, out);
}
