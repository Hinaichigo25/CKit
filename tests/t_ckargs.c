#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckargs.h"

#include <string.h>

static const char *const flags[] = {"--look", "-v", "--cpu", NULL}, *const options[] = {"--price", "--year", "-n", "--name", NULL};
#define READ(c, ...) ck_cmd_read(&(c), (const char *const[]){__VA_ARGS__}, sizeof((const char *const[]){__VA_ARGS__}) / sizeof(char *), flags, options)

CTEST_SUITE("args") {
    CTEST("plain words, flags and values") {
        ck_cmd c = {0};
        CHECK(READ(c, "add", "Bread", "--price", "2.47", "--look", "white", "--year=2026", "-n", "3", "-v"));
        CHECK_EQ_INT((int)c.nplain, 3);
        CHECK_EQ_STR(ck_cmd_plain(&c, 0), "add");
        CHECK_EQ_STR(ck_cmd_plain(&c, 2), "white");
        CHECK(ck_cmd_plain(&c, 3) == NULL);
        CHECK(ck_cmd_flag(&c, "--look") && ck_cmd_flag(&c, "-v") && !ck_cmd_flag(&c, "--cpu"));
        CHECK_EQ_STR(ck_cmd_text(&c, "--price"), "2.47");
        CHECK_EQ_STR(ck_cmd_text(&c, "--year"), "2026");
        CHECK(ck_cmd_text(&c, "--name") == NULL && ck_cmd_text(&c, "--look") == NULL);
        CHECK(ck_cmd_flag(&c, "--price")); /* given */
        double price = 0, other = 7;
        int64_t year = 0, n = 0;
        CHECK(ck_cmd_num(&c, "--price", &price) && ck_cmd_num(&c, "--name", &other));
        CHECK_NEAR(price, 2.47, 0);
        CHECK_NEAR(other, 7, 0); /* not given: left alone */
        CHECK(ck_cmd_int(&c, "--year", 1900, 2100, &year) && ck_cmd_int(&c, "-n", 0, 9, &n));
        CHECK(year == 2026 && n == 3);
        CHECK(!ck_cmd_int(&c, "--year", 0, 99, &year));
        CHECK(strstr(ck_error(), "--year wants a whole number from 0 to 99, not \"2026\"") != NULL);
        CHECK(!ck_cmd_int(&c, "--price", 0, 99, &n));
        CHECK(year == 2026 && n == 3);
        ck_cmd_free(&c);
        CHECK(c.nplain == 0 && ck_cmd_plain(&c, 0) == NULL && !ck_cmd_flag(&c, "--look"));
    }
    CTEST("the last one counts, = may be in the value, and -- ends the options") {
        ck_cmd c = {0};
        CHECK(READ(c, "--price", "1", "--price=2", "--name=a=b", "--name", "--look", "--", "--price", "-v", "--"));
        CHECK_EQ_STR(ck_cmd_text(&c, "--price"), "2");
        CHECK_EQ_STR(ck_cmd_text(&c, "--name"), "--look"); /* what follows an option is its value, whatever it looks like */
        CHECK(!ck_cmd_flag(&c, "--look") && !ck_cmd_flag(&c, "-v"));
        CHECK_EQ_INT((int)c.nplain, 3);
        CHECK_EQ_STR(ck_cmd_plain(&c, 0), "--price");
        CHECK_EQ_STR(ck_cmd_plain(&c, 2), "--");
        CHECK(READ(c, "--name=")); /* reading again starts over */
        CHECK_EQ_STR(ck_cmd_text(&c, "--name"), "");
        CHECK(c.nplain == 0 && ck_cmd_text(&c, "--price") == NULL);
        ck_cmd_free(&c);
    }
    CTEST("one dash: an option only if listed, so numbers below zero stay plain") {
        ck_cmd c = {0};
        CHECK(READ(c, "-5", "-", "-x", "-n", "-7", "-vv", "a=b"));
        CHECK_EQ_INT((int)c.nplain, 5);
        CHECK_EQ_STR(ck_cmd_plain(&c, 0), "-5");
        CHECK_EQ_STR(ck_cmd_plain(&c, 1), "-");
        CHECK_EQ_STR(ck_cmd_plain(&c, 3), "-vv");
        CHECK_EQ_STR(ck_cmd_plain(&c, 4), "a=b");
        CHECK_EQ_STR(ck_cmd_text(&c, "-n"), "-7");
        CHECK(!ck_cmd_flag(&c, "-v"));
        ck_cmd_free(&c);
    }
    CTEST("mistakes are refused, in words") {
        ck_cmd c = {0};
        CHECK(!READ(c, "add", "--prize", "2"));
        CHECK_EQ_STR(ck_error(), "There is no option --prize");
        CHECK(c.nplain == 0 && c.plain == NULL);
        CHECK(!READ(c, "--pric=2"));
        CHECK_EQ_STR(ck_error(), "There is no option --pric");
        CHECK(!READ(c, "add", "--price"));
        CHECK_EQ_STR(ck_error(), "--price wants something after it");
        CHECK(!READ(c, "--look=yes"));
        CHECK_EQ_STR(ck_error(), "--look takes nothing after it");
        CHECK(READ(c, "--price", "cheap", "--year", "12x"));
        double p = 1;
        int64_t y = 1;
        CHECK(!ck_cmd_num(&c, "--price", &p));
        CHECK_EQ_STR(ck_error(), "--price wants a number, not \"cheap\"");
        CHECK(!ck_cmd_int(&c, "--year", 0, 9999, &y));
        CHECK(p == 1 && y == 1);
        ck_cmd_free(&c);
    }
    CTEST("nothing at all, and no lists") {
        ck_cmd c = {0};
        CHECK(ck_cmd_read(&c, NULL, 0, flags, options));
        CHECK(c.nplain == 0);
        const char *const words[] = {"a", "-b", "c"};
        CHECK(ck_cmd_read(&c, words, 3, NULL, NULL));
        CHECK_EQ_INT((int)c.nplain, 3);
        CHECK(!ck_cmd_read(&c, (const char *const[]){"--x"}, 1, NULL, NULL));
        ck_cmd_free(&c);
        ck_cmd_free(&c);
    }
}
CTEST_MAIN()
