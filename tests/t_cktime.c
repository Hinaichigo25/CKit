#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cktime.h"

#include <time.h>

static bool same(ck_when a, ck_when b) {
    return a.year == b.year && a.month == b.month && a.day == b.day && a.hour == b.hour && a.minute == b.minute && a.second == b.second;
}
#define FAILS(call, words)                \
    do {                                  \
        CHECK(!(call));                   \
        CHECK_EQ_STR(ck_error(), words);  \
    } while (0)

CTEST_SUITE("days") {
    CTEST("months and leap years") {
        CHECK(ck_month_days(2026, 1) == 31 && ck_month_days(2026, 2) == 28 && ck_month_days(2024, 2) == 29);
        CHECK(ck_month_days(1900, 2) == 28 && ck_month_days(2000, 2) == 29 && ck_month_days(2026, 4) == 30);
        CHECK(ck_month_days(2026, 0) == 0 && ck_month_days(2026, 13) == 0);
        CHECK(ck_date_ok(2024, 2, 29) && !ck_date_ok(2026, 2, 29) && !ck_date_ok(2026, 4, 31) && !ck_date_ok(2026, 0, 1));
        CHECK(!ck_date_ok(0, 1, 1) && ck_date_ok(1, 1, 1) && ck_date_ok(9999, 12, 31) && !ck_date_ok(10000, 1, 1) && !ck_date_ok(2026, 1, 0));
    }
    CTEST("a day's number, and back, for every day of 800 years") {
        CHECK(ck_day(1970, 1, 1) == 0 && ck_day(1970, 1, 2) == 1 && ck_day(1969, 12, 31) == -1);
        CHECK(ck_day(2000, 3, 1) == 11017 && ck_day(2026, 12, 22) == 20809 && ck_day(1, 1, 1) == -719162);
        int wrong = 0, y = 1600, m = 1, d = 1;
        for (int64_t n = ck_day(1600, 1, 1); n < ck_day(2400, 1, 1); n++) {
            int yy, mm, dd;
            ck_day_date(n, &yy, &mm, &dd);
            wrong += yy != y || mm != m || dd != d || ck_day(y, m, d) != n;
            if (++d > ck_month_days(y, m)) d = 1, m++;
            if (m > 12) m = 1, y++;
        }
        CHECK_EQ_INT(wrong, 0);
        CHECK(y == 2400 && m == 1 && d == 1);
        int yy;
        ck_day_date(ck_day(1, 1, 1), &yy, NULL, NULL); CHECK(yy == 1);
        ck_day_date(ck_day(9999, 12, 31), &yy, NULL, NULL); CHECK(yy == 9999);
    }
    CTEST("what is too large carries over") {
        CHECK(ck_day(2026, 13, 1) == ck_day(2027, 1, 1) && ck_day(2026, 0, 1) == ck_day(2025, 12, 1));
        CHECK(ck_day(2026, 3, 0) == ck_day(2026, 2, 28) && ck_day(2024, 3, 0) == ck_day(2024, 2, 29));
        CHECK(ck_day(2026, 1, 32) == ck_day(2026, 2, 1) && ck_day(2026, -11, 1) == ck_day(2025, 1, 1) && ck_day(2026, 25, 1) == ck_day(2028, 1, 1));
    }
    CTEST("days of the week") {
        CHECK(ck_weekday(0) == 3 && ck_weekday(ck_day(2026, 12, 22)) == 1 && ck_weekday(ck_day(2026, 12, 27)) == 6);
        CHECK(ck_weekday(ck_day(2026, 12, 28)) == 0 && ck_weekday(-1) == 2 && ck_weekday(-4) == 6 && ck_weekday(ck_day(1, 1, 1)) == 0);
    }
}

CTEST_SUITE("moments") {
    CTEST("UTC, both ways") {
        CHECK(same(ck_utc(0), (ck_when){1970, 1, 1, 0, 0, 0}) && same(ck_utc(-1), (ck_when){1969, 12, 31, 23, 59, 59}));
        CHECK(same(ck_utc(1798056313), (ck_when){2026, 12, 23, 20, 5, 13}));
        CHECK(ck_from_utc((ck_when){2026, 12, 23, 20, 5, 13}) == 1798056313 && ck_from_utc((ck_when){1969, 12, 31, 23, 59, 59}) == -1);
        CHECK(ck_from_utc((ck_when){2026, 12, 31, 25, 61, 61}) == ck_from_utc((ck_when){2027, 1, 1, 2, 2, 1}));
        int wrong = 0;
        for (int64_t t = -5000000000; t < 9000000000; t += 86399 * 37 + 11) wrong += ck_from_utc(ck_utc(t)) != t;
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("this PC's clock agrees with C's, and comes back") {
        int wrong = 0;
        for (int month = 1; month <= 12; month++) { /* noon UTC on the 15th: far from any change of the clocks */
            int64_t t = ck_from_utc((ck_when){2026, month, 15, 12, 0, 0});
            time_t c = (time_t)t;
            struct tm *l = localtime(&c);
            ck_when w = ck_local(t);
            wrong += !same(w, (ck_when){l->tm_year + 1900, l->tm_mon + 1, l->tm_mday, l->tm_hour, l->tm_min, l->tm_sec}) || ck_from_local(w) != t;
        }
        CHECK_EQ_INT(wrong, 0);
        int64_t now = ck_now();
        CHECK(now > 1790000000 && ck_from_local((ck_when){2026, 7, 15, 36, 0, 0}) == ck_from_local((ck_when){2026, 7, 16, 12, 0, 0}));
        ck_when w = ck_local(now);
        int64_t today = ck_today();
        CHECK(today == ck_day(w.year, w.month, w.day) || today == ck_day(w.year, w.month, w.day) + 1); /* midnight may pass in between */
        CHECK(same(ck_local(-400000000000), ck_utc(-400000000000))); /* long before Windows' calendar: left as it is */
    }
}

CTEST_SUITE("as text") {
    CTEST("writing") {
        char d[11], s[21];
        ck_date_text(ck_day(2026, 12, 22), d); CHECK_EQ_STR(d, "2026-12-22");
        ck_date_text(ck_day(1, 1, 1), d); CHECK_EQ_STR(d, "0001-01-01");
        ck_date_text(0, d); CHECK_EQ_STR(d, "1970-01-01");
        ck_stamp(1798056313, s); CHECK_EQ_STR(s, "2026-12-23T20:05:13Z");
        ck_stamp(-1, s); CHECK_EQ_STR(s, "1969-12-31T23:59:59Z");
    }
    CTEST("reading dates") {
        int64_t day = 77;
        CHECK(ck_parse_date("2026-12-22", &day) && day == ck_day(2026, 12, 22));
        CHECK(ck_parse_date("  2024-02-29\n", &day) && day == ck_day(2024, 2, 29));
        day = 77;
        static const char *const bad[] = {"", "2026-12", "2026-13-01", "2026-02-29", "2026-1-5", "26-12-22", "2026/12/22", "2026-12-22T10:00", "2026-12-22 x", "0000-01-01", "2026-12-2 2"};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
            if (ck_parse_date(bad[i], &day) || day != 77) { printf("  took \"%s\"\n", bad[i]); CHECK(false); }
        FAILS(ck_parse_date("soon", &day), "\"soon\" is not a date like 2026-12-22");
    }
    CTEST("reading moments") {
        int64_t t = 0, want = 1798056313;
        CHECK(ck_parse_stamp("2026-12-23T20:05:13Z", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-23 20:05:13", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-23T20:05:13.999z", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-23T13:05:13-07:00", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-24T05:05:13+0900", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-24T01:35:13+05:30", &t) && t == want);
        CHECK(ck_parse_stamp("2026-12-23T21:05:13+01", &t) && t == want);
        CHECK(ck_parse_stamp(" 2026-12-23T20:05 ", &t) && t == want - 13);
        CHECK(ck_parse_stamp("2026-12-23", &t) && t == ck_day(2026, 12, 23) * 86400);
        CHECK(ck_parse_stamp("2016-12-31T23:59:60Z", &t) && t == ck_day(2017, 1, 1) * 86400);
        t = 77;
        static const char *const bad[] = {"", "2026-12-23T", "2026-12-23T24:00", "2026-12-23T20:60", "2026-12-23T20", "2026-12-23T20:05:", "2026-12-23T20:05:13.", "2026-12-23T20:05:13+", "2026-12-23T20:05:13+7",
                                          "2026-12-23T20:05:13 UTC", "2026-12-23T20:05:13Zx", "2026-12-23T20:05:13+24:00", "2026-12-23T2005", "20261223T200513Z"};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
            if (ck_parse_stamp(bad[i], &t) || t != 77) { printf("  took \"%s\"\n", bad[i]); CHECK(false); }
        FAILS(ck_parse_stamp("noon", &t), "\"noon\" is not a time like 2026-12-22T20:05:13Z");

        char s[21];
        ck_stamp(want, s);
        CHECK(ck_parse_stamp(s, &t) && t == want); /* what ck_stamp writes reads back */
    }
    CTEST("text that names no place is this PC's clock for ck_parse_local") {
        int64_t t = 0;
        CHECK(ck_parse_local("2026-07-15 12:00:00", &t) && t == ck_from_local((ck_when){2026, 7, 15, 12, 0, 0}));
        CHECK(ck_parse_local("2026-07-15", &t) && t == ck_from_local((ck_when){2026, 7, 15, 0, 0, 0}));
        CHECK(ck_parse_local("2026-07-15T12:00:00Z", &t) && t == ck_from_utc((ck_when){2026, 7, 15, 12, 0, 0}));
        CHECK(ck_parse_local("2026-07-15T12:00:00+02:00", &t) && t == ck_from_utc((ck_when){2026, 7, 15, 10, 0, 0}));
    }
}

CTEST_SUITE("waiting") {
    CTEST("a short sleep is short, and a long one is not cut") {
        double a = ck_seconds();
        for (int i = 0; i < 20; i++) ck_sleep(0.002);
        double took = ck_seconds() - a;
#if defined(__CYGWIN__) || defined(__APPLE__)
        CHECK(took >= 0.040 && took < 0.600); /* Cygwin tick quantization / macOS VM timer coalescing */
#else
        CHECK(took >= 0.040 && took < 0.200); /* twenty Sleep(2) would take 0.3 s and more */
#endif
        a = ck_seconds(), ck_sleep(0.12), took = ck_seconds() - a;
#ifdef __APPLE__
        CHECK(took >= 0.119 && took < 0.50);
#else
        CHECK(took >= 0.119 && took < 0.25);
#endif
        a = ck_seconds(), ck_sleep(0), ck_sleep(-1), ck_sleep(0.0 / 1e300 * 0), took = ck_seconds() - a;
        CHECK(took < 0.01);
    }
}

CTEST_MAIN()
