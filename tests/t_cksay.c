#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cksay.h"
#include "cktime.h"

#include <math.h>
#include <string.h>

#define SIZE(n, want) CHECK_EQ_STR(ck_say_size((n), s), want)
#define DUR(x, want) CHECK_EQ_STR(ck_say_duration((x), s), want)

CTEST_SUITE("say") {
    char s[CK_SAY];
    CTEST("sizes") {
        SIZE(0, "0 bytes");
        SIZE(1, "1 byte");
        SIZE(999, "999 bytes");
        SIZE(1000, "0.98 KB"); /* Explorer says so too */
        SIZE(1024, "1.00 KB");
        SIZE(1536, "1.50 KB");
        SIZE(10239, "10.0 KB");
        SIZE(102400, "100 KB");
        SIZE(1023 * 1024, "1.00 MB"); /* 1023 KB reads as 1000: the next unit */
        SIZE(1048576, "1.00 MB");
        SIZE(3378500, "3.22 MB");
        SIZE(1500000000, "1.40 GB");
        SIZE(INT64_MAX, "8.00 EB");
        SIZE(-2048, "-2.00 KB");
        SIZE(-1, "-1 byte");
        CHECK_EQ_STR(ck_say_speed(1258291.2, s), "1.20 MB/s");
        CHECK_EQ_STR(ck_say_speed(0, s), "0 bytes/s");
        CHECK_EQ_STR(ck_say_speed(0.2, s), "0 bytes/s");
        CHECK_EQ_STR(ck_say_speed(NAN, s), "?");
    }
    CTEST("counts and numbers") {
        CHECK_EQ_STR(ck_say_count(0, s), "0");
        CHECK_EQ_STR(ck_say_count(999, s), "999");
        CHECK_EQ_STR(ck_say_count(1000, s), "1,000");
        CHECK_EQ_STR(ck_say_count(1234567, s), "1,234,567");
        CHECK_EQ_STR(ck_say_count(-123, s), "-123");
        CHECK_EQ_STR(ck_say_count(-1234, s), "-1,234");
        CHECK_EQ_STR(ck_say_count(INT64_MIN, s), "-9,223,372,036,854,775,808");
        CHECK_EQ_STR(ck_say_number(1234.5, 2, s), "1,234.50");
        CHECK_EQ_STR(ck_say_number(-1234567.891, 1, s), "-1,234,567.9");
        CHECK_EQ_STR(ck_say_number(999.999, 2, s), "1,000.00");
        CHECK_EQ_STR(ck_say_number(0.5, 0, s), "0");
        CHECK_EQ_STR(ck_say_number(-0.001, 2, s), "0.00");
        CHECK_EQ_STR(ck_say_number(-0.006, 2, s), "-0.01");
        CHECK_EQ_STR(ck_say_number(12, -3, s), "12");
        CHECK_EQ_STR(ck_say_number(1.0 / 3, 50, s), "0.333333333");
        CHECK_EQ_STR(ck_say_number(NAN, 2, s), "?");
        CHECK_EQ_STR(ck_say_number(INFINITY, 2, s), "?");
        CHECK_EQ_STR(ck_say_number(1e300, 2, s), "?");
        CHECK_EQ_STR(ck_say_things(0, "file", "files", s), "no files");
        CHECK_EQ_STR(ck_say_things(1, "file", "files", s), "1 file");
        CHECK_EQ_STR(ck_say_things(1200, "file", "files", s), "1,200 files");
        CHECK_EQ_STR(ck_say_things(2, "a name that is much too long for the room there is", "x", s), "2 x");
        CHECK(strlen(ck_say_things(1, "a name that is much too long for the room there is here", "x", s)) < CK_SAY); /* cut, never past the end */
    }
    CTEST("how far along") {
        CHECK_EQ_STR(ck_say_percent(0, 200, s), "0%");
        CHECK_EQ_STR(ck_say_percent(1, 2000, s), "<1%");
        CHECK_EQ_STR(ck_say_percent(84, 200, s), "42%");
        CHECK_EQ_STR(ck_say_percent(1999, 2000, s), "99%");
        CHECK_EQ_STR(ck_say_percent(2000, 2000, s), "100%");
        CHECK_EQ_STR(ck_say_percent(2500, 2000, s), "100%");
        CHECK_EQ_STR(ck_say_percent(-5, 2000, s), "0%");
        CHECK_EQ_STR(ck_say_percent(5, 0, s), "?");
        CHECK_EQ_STR(ck_say_percent(NAN, 5, s), "?");
    }
    CTEST("how long") {
        DUR(0, "0 ms");
        DUR(0.25, "250 ms");
        DUR(0.9996, "1.0 s");
        DUR(2.5, "2.5 s");
        DUR(9.96, "10 s");
        DUR(42.4, "42 s");
        DUR(59.6, "1 min");
        DUR(125, "2 min 5 s");
        DUR(3599.6, "1 h");
        DUR(7500, "2 h 5 min");
        DUR(7200, "2 h");
        DUR(86400, "1 d");
        DUR(273600, "3 d 4 h");
        DUR(86400.0 * 1500, "1,500 d");
        DUR(-2.5, "-2.5 s");
        DUR(-0.0001, "0 ms");
        DUR(1e300, "104,166,666,666 d 16 h");
        DUR(NAN, "?");
    }
    CTEST("how long ago, and how far ahead") {
        int64_t now = ck_from_local((ck_when){2026, 12, 23, 13, 0, 0});
#define AGO(sec, want) CHECK_EQ_STR(ck_say_ago(now - (int64_t)(sec), now, s), want)
        AGO(0, "just now");
        AGO(59, "just now");
        AGO(60, "1 minute ago");
        AGO(300, "5 minutes ago");
        AGO(3600, "1 hour ago");
        AGO(23 * 3600, "23 hours ago");
        AGO(24 * 3600, "yesterday");
        AGO(36 * 3600, "yesterday"); /* 1 at night the day before */
        AGO(38 * 3600, "2 days ago"); /* 11 at night two days before */
        AGO(3 * 86400, "3 days ago");
        AGO(13 * 86400, "13 days ago");
        AGO(14 * 86400, "2 weeks ago");
        AGO(59 * 86400, "8 weeks ago");
        AGO(61 * 86400, "2 months ago");
        AGO(150 * 86400, "4 months ago");
        AGO(729 * 86400, "23 months ago");
        AGO(731 * 86400, "2 years ago");
        AGO(-30, "just now");
        AGO(-300, "in 5 minutes");
        AGO(-3600, "in 1 hour");
        AGO(-24 * 3600, "tomorrow");
        AGO(-3 * 86400, "in 3 days");
        AGO(-800 * 86400, "in 2 years");
        AGO(4000.0 * 365.25 * 86400, "4,000 years ago");
#define SHORT(sec, want) CHECK_EQ_STR(ck_say_ago_short(now - (int64_t)(sec), now, s), want)
        SHORT(59, "now");
        SHORT(-59, "now");
        SHORT(300, "5 min");
        SHORT(3600, "1 h");
        SHORT(24 * 3600, "1 d");
        SHORT(38 * 3600, "2 d");
        SHORT(15 * 86400, "2 wk");
        SHORT(150 * 86400, "4 mo");
        SHORT(800 * 86400, "2 y");
        SHORT(-300, "+5 min");
        SHORT(-24 * 3600, "+1 d");
    }
    CTEST("days without a time") {
        int64_t today = ck_day(2026, 12, 25);
#define DAY(day, want) CHECK_EQ_STR(ck_say_day_ago(day, today, s), want)
        DAY(today, "today");
        DAY(today - 1, "yesterday");
        DAY(today + 1, "tomorrow");
        DAY(ck_day(2026, 12, 20), "5 days ago");
        DAY(today + 3, "in 3 days");
        DAY(today - 14, "2 weeks ago");
        DAY(ck_day(2026, 5, 25), "7 months ago");
        DAY(ck_day(2028, 12, 31), "in 2 years");
    }
}
CTEST_MAIN()
