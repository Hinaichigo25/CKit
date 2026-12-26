#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckconfig.h"
#include "ckpath.h"
#include "cktime.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TMP "tests/bin/config_tmp"

/* A mistake in the file: what is said about it. */
#define SAYS(text, words)                               \
    do {                                                \
        ck_config *c_ = ck_config_read(text, "a.toml"); \
        CHECK(c_ == NULL);                              \
        if (c_) ck_config_free(c_);                     \
        else CHECK_EQ_STR(ck_error(), "a.toml, " words); \
    } while (0)
#define PROBLEMS(c, words)                 \
    do {                                   \
        char *p_ = ck_config_problems(c);  \
        CHECK_EQ_STR(p_ ? p_ : "", words); \
        free(p_);                          \
    } while (0)

static const char everything[] =
    "# every kind of value\n"
    "title = \"My library\"   # a comment after a value\n"
    "plain = 'C:\\Users\\me'\n"
    "escaped = \"tab\\there, quote \\\", caf\\u00e9, \\U0001F3B5, \\\\\"\n"
    "many = \"\"\"\n"
    "first line\n"
    "second \\\n"
    "     joined, with \"\"two\"\" quotes\"\"\"\n"
    "raw = '''\n"
    "C:\\no\\escapes 'here'\n"
    "'''\n"
    "count = 1_000_000\n"
    "minus = -17\n"
    "hex = 0xFF_ff\n"
    "octal = 0o755\n"
    "bits = 0b1010\n"
    "pi = 3.14159\n"
    "big = 6.02e23\n"
    "small = -1E-3\n"
    "forever = inf\n"
    "never = -inf\n"
    "unknown = nan\n"
    "on = true\n"
    "off = false\n"
    "day = 2026-12-24\n"
    "at = 2026-12-24T18:30:00Z\n"
    "there = 2026-12-24 18:30:00+01:00\n"
    "here = 2026-12-24 18:30:00\n"
    "clock = 18:30:00\n"
    "sizes = [1, 2, 3,]\n"
    "mixed = [\n"
    "  \"a\",   # comments are fine in a list\n"
    "  2,\n"
    "  [3, 4],\n"
    "  {x = 1, y.z = 2},\n"
    "]\n"
    "point = { x = 1, y = 2 }\n"
    "dotted.key.deep = \"down\"\n"
    "\"quoted key\" = 1\n"
    "'a.b' = 2\n"
    "caf\xc3\xa9 = 3\n"
    "\n"
    "[window]\n"
    "width = 1280\n"
    "dark = true\n"
    "\n"
    "[window.inner]\n"
    "pad = 4\n"
    "\n"
    "[servers.\"example.com\"]\n"
    "port = 443\n"
    "\n"
    "[[folder]]\n"
    "path = 'D:\\Music'\n"
    "deep = true\n"
    "[folder.limits]\n"
    "files = 10\n"
    "\n"
    "[[folder]]\n"
    "path = 'E:\\More'\n";

CTEST_SUITE("config files") {
    CTEST("every kind of value in TOML") {
        ck_config *c = ck_config_read(everything, "a.toml");
        if (!c) printf("  %s\n", ck_error());
        CHECK(c != NULL);
        if (!c) return;
        CHECK_EQ_STR(ck_config_text(c, "title", ""), "My library");
        CHECK_EQ_STR(ck_config_text(c, "plain", ""), "C:\\Users\\me");
        CHECK_EQ_STR(ck_config_text(c, "escaped", ""), "tab\there, quote \", caf\xc3\xa9, \xf0\x9f\x8e\xb5, \\");
        CHECK_EQ_STR(ck_config_text(c, "many", ""), "first line\nsecond joined, with \"\"two\"\" quotes");
        CHECK_EQ_STR(ck_config_text(c, "raw", ""), "C:\\no\\escapes 'here'\n");
        CHECK(ck_config_int(c, "count", 0) == 1000000 && ck_config_int(c, "minus", 0) == -17 && ck_config_int(c, "hex", 0) == 0xFFFF);
        CHECK(ck_config_int(c, "octal", 0) == 0755 && ck_config_int(c, "bits", 0) == 10);
        CHECK(ck_config_num(c, "pi", 0) == 3.14159 && ck_config_num(c, "big", 0) == 6.02e23 && ck_config_num(c, "small", 0) == -1e-3);
        CHECK(ck_config_num(c, "forever", 0) == INFINITY && ck_config_num(c, "never", 0) == -INFINITY && isnan(ck_config_num(c, "unknown", 0)));
        CHECK(ck_config_num(c, "count", 0) == 1e6); /* a whole number where any number is asked for */
        CHECK(ck_config_bool(c, "on", false) && !ck_config_bool(c, "off", true));
        int64_t utc = ck_from_utc((ck_when){2026, 12, 24, 18, 30, 0});
        CHECK(ck_config_moment(c, "at", 0) == utc && ck_config_moment(c, "there", 0) == utc - 3600);
        CHECK(ck_config_moment(c, "here", 0) == ck_from_local((ck_when){2026, 12, 24, 18, 30, 0}));
        CHECK(ck_config_moment(c, "day", 0) == ck_from_local((ck_when){2026, 12, 24, 0, 0, 0}));
        CHECK_EQ_STR(ck_config_text(c, "day", ""), "2026-12-24"); /* a date as text is what was written */
        CHECK_EQ_STR(ck_config_text(c, "clock", ""), "18:30:00");
        CHECK(ck_config_count(c, "sizes") == 3 && ck_config_int(c, "sizes[2]", 0) == 3 && ck_config_int(c, "sizes[3]", -1) == -1);
        CHECK(ck_config_count(c, "mixed") == 4 && ck_config_int(c, "mixed[2][1]", 0) == 4 && ck_config_int(c, "mixed[3].y.z", 0) == 2);
        CHECK_EQ_STR(ck_config_text(c, "mixed[0]", ""), "a");
        CHECK(ck_config_int(c, "point.x", 0) == 1 && ck_config_count(c, "point") == 2);
        CHECK_EQ_STR(ck_config_text(c, "dotted.key.deep", ""), "down");
        CHECK(ck_config_int(c, "quoted key", 0) == 1 && ck_config_int(c, "\"a.b\"", 0) == 2 && ck_config_int(c, "caf\xc3\xa9", 0) == 3);
        CHECK(ck_config_int(c, "window.width", 0) == 1280 && ck_config_bool(c, "window.dark", false) && ck_config_int(c, "window.inner.pad", 0) == 4);
        CHECK(ck_config_int(c, "servers.\"example.com\".port", 0) == 443);
        CHECK_EQ_STR(ck_config_name(c, "servers", 0), "example.com");
        CHECK(!ck_config_name(c, "servers", 1) && !ck_config_name(c, "nothing", 0));
        CHECK_EQ_INT(ck_config_count(c, "folder"), 2);
        CHECK_EQ_STR(ck_config_textf(c, "", "folder[%d].path", 0), "D:\\Music");
        CHECK_EQ_STR(ck_config_textf(c, "", "folder[%d].path", 1), "E:\\More");
        CHECK(ck_config_boolf(c, false, "folder[%d].deep", 0) && !ck_config_boolf(c, false, "folder[%d].deep", 1));
        CHECK(ck_config_intf(c, 0, "folder[%d].limits.files", 0) == 10 && ck_config_numf(c, 1.5, "folder[%d].limits.files", 1) == 1.5);
        /* what is not there gives the other value, and that is no problem */
        CHECK(ck_config_int(c, "window.height", 720) == 720 && !ck_config_has(c, "window.height") && ck_config_has(c, "window"));
        CHECK_EQ_STR(ck_config_text(c, "nothing.at.all", "fallback"), "fallback");
        CHECK(ck_config_count(c, "nothing") == 0 && ck_config_count(c, "title") == 0 && ck_config_count(c, "") > 30);
        CHECK_EQ_STR(ck_config_where(c, "window.dark"), "a.toml, line 45");
        CHECK_EQ_STR(ck_config_where(c, "window.nothing"), "a.toml");
        CHECK(!ck_config_changed(c)); /* it came from text, not from a file */
        ck_config_free(c);
        ck_config_free(NULL);
        c = ck_config_read("", "empty");
        CHECK(c && ck_config_count(c, "") == 0 && !ck_config_problems(c));
        ck_config_free(c);
        c = ck_config_read("\xef\xbb\xbf" "a = 1\r\nb = \"\"\"x\r\ny\"\"\"\r\n[t]\r\nc = [1,\r\n2]\r\n", "windows"); /* Notepad's mark and line ends */
        CHECK(c && ck_config_int(c, "a", 0) == 1 && ck_config_int(c, "t.c[1]", 0) == 2);
        if (c) CHECK_EQ_STR(ck_config_text(c, "b", ""), "x\ny");
        ck_config_free(c);
    }
    CTEST("mistakes in the file are told with their line") {
        SAYS("a = 1\nb = \n", "line 2: \"b = \" has nothing after the =");
        SAYS("a = 1\nwidth\n", "line 2: \"width\" has no = and no value");
        SAYS("width 1280\n", "line 1: an = is missing after \"width\"");
        SAYS("= 5\n", "line 1: there is no name before the =");
        SAYS("a = 1\n\n\ntitle = \"Hello\nb = 2\n", "line 4: the text that starts with \" is never closed");
        SAYS("t = 'Hello\n", "line 1: the text that starts with ' is never closed");
        SAYS("a = 1\nt = \"\"\"Hello\nmore\n", "line 2: the text that starts with three \" is never closed");
        SAYS("path = \"C:\\Users\"\n", "line 1: \\U must be followed by 8 digits (0-9, a-f) that name a character");
        SAYS("path = \"C:\\qt\"\n",
             "line 1: \\q in a text means nothing. For a \\ itself write \\\\, or put the text in '...', where a \\ is just a \\");
        SAYS("name = hello\n", "line 1: text goes in quotes: \"hello\"");
        SAYS("name = hello world\n", "line 1: text goes in quotes: \"hello\"");
        SAYS("path = C:\\Tools\n", "line 1: text goes in quotes: \"C:\\Tools\"");
        SAYS("a = 1 2\n", "line 1: after the value comes \"2\", which does not belong there. One setting to a line; text with spaces goes in quotes");
        SAYS("a = 12abc\n", "line 1: \"12abc\" is no number");
        SAYS("a = 1.\n", "line 1: \"1.\" is no number");
        SAYS("a = .5\n", "line 1: \".5\" is no number");
        SAYS("a = 007\n", "line 1: \"007\": a number does not start with 0 (for other bases there are 0x, 0o and 0b)");
        SAYS("a = 1__0\n", "line 1: \"1__0\": an _ in a number belongs between two digits");
        SAYS("a = 99999999999999999999\n", "line 1: \"99999999999999999999\" is too large for a whole number");
        SAYS("a = 0xZZ\n", "line 1: \"0xZZ\" is no number, or too large");
        SAYS("d = 2026-13-45\n", "line 1: \"2026-13-45\" is no date: write 2026-12-24, or 2026-12-24 18:30:00, or with Z or +01:00 behind it");
        SAYS("t = 25:00\n", "line 1: \"25:00\" is no date: write 2026-12-24, or 2026-12-24 18:30:00, or with Z or +01:00 behind it");
        SAYS("a = 1\na = 2\n", "line 2: \"a\" is there twice: the first time in line 1");
        SAYS("[a]\nx = 1\n[b]\n[a]\n", "line 4: the section [a] is there twice: the first time in line 1");
        SAYS("a = 1\n[a]\n", "line 2: \"a\" already has a value (line 1), so it can't be a section");
        SAYS("a = 1\na.b = 2\n", "line 2: \"a\" already has a value (line 1), so nothing can be put inside it");
        SAYS("p = {x = 1}\np.y = 2\n", "line 2: \"p\" was written out whole in { } (line 1): add to it there");
        SAYS("p = {x = 1}\n[p]\n", "line 2: \"p\" was written out whole in { } (line 1): add to it there");
        SAYS("l = [1]\n[[l]]\n", "line 2: \"l\" is a list written out in [ ] (line 1): add to it there");
        SAYS("[[l]]\n[l]\n", "line 2: \"l\" is a list of sections (line 1): write [[l]] for one more");
        SAYS("[l]\n[[l]]\n", "line 2: \"l\" is a section (line 1), so it can't be a list of sections too");
        SAYS("[a.b]\n[a]\nb.c = 1\n", "line 3: \"b\" has a [section] of its own (line 1): put this there");
        SAYS("a.b = 1\n[a]\n", "line 2: the section [a] is there twice: the first time in line 1");
        SAYS("[window\nw = 1\n", "line 1: the [ of the section name is never closed with ]");
        SAYS("[[folder]\n", "line 1: the [ of the section name is never closed with ]]");
        SAYS("[]\n", "line 1: a name is expected here, made of letters, digits, - and _ (others go in quotes)");
        SAYS("[a] b = 1\n", "line 1: after the section name comes \"b = 1\", which does not belong there. One setting to a line; text with spaces goes in quotes");
        SAYS("x = 1\nl = [1, 2\ny = 3\n", "line 3: a , is missing between two items of the list");
        SAYS("x = 1\nl = [1, 2,\n", "line 2: the list that starts with [ is never closed with ]");
        SAYS("l = [1 2]\n", "line 1: a , is missing between two items of the list");
        SAYS("p = {x = 1 y = 2}\n", "line 1: a , is missing between two settings in { }");
        SAYS("p = {x = 1\n", "line 1: the { is never closed with }");
        SAYS("my key = 1\n", "line 1: an = is missing after \"my\"");
        SAYS("a = \"x\x01y\"\n", "line 1: there is a character in the text that can't be typed (number 1); write it as \\u0001");
        SAYS("a = \n", "line 1: \"a = \" has nothing after the =");
        SAYS("a = # nothing\n", "line 1: \"a = \" has nothing after the =");
        SAYS("l = [1, = ]\n", "line 1: a value is expected here, not =");
        SAYS("l = [1,", "line 1: the list that starts with [ is never closed with ]");
        SAYS("p = {a = \n}\n", "line 1: a value is expected here, not the end of the line");
    }
    CTEST("values of the wrong kind, and names nobody asked for") {
        ck_config *c = ck_config_read("title = \"Library\"\n"
                                      "[window]\n"
                                      "width = \"wide\"\n"
                                      "height = 99999\n"
                                      "drak = true\n"
                                      "opacity = 1.5\n"
                                      "size = \"huge\"\n"
                                      "since = 18:30\n"
                                      "ratio = 2\n"
                                      "[plugins.mine]\n"
                                      "anything = 1\n"
                                      "[extra]\n"
                                      "a = 1\n"
                                      "b = 2\n"
                                      "[[folder]]\n"
                                      "path = 'D:\\Music'\n"
                                      "[[folder]]\n"
                                      "paht = 'E:\\'\n",
                                      "app.toml");
        CHECK(c != NULL);
        if (!c) return;
        for (int twice = 0; twice < 2; twice++) { /* asked every frame: said once */
            CHECK_EQ_STR(ck_config_text(c, "title", ""), "Library");
            CHECK(ck_config_int(c, "window.width", 1024) == 1024);
            CHECK(ck_config_int_in(c, "window.height", 100, 10000, 768) == 768);
            CHECK(!ck_config_bool(c, "window.dark", false));
            CHECK(ck_config_num_in(c, "window.opacity", 0, 1, 1) == 1);
            CHECK(ck_config_choice(c, "window.size", "small medium large", 1) == 1);
            CHECK(ck_config_moment(c, "window.since", 5) == 5);
            CHECK(ck_config_text(c, "window.ratio", NULL) == NULL);
            CHECK(!ck_config_need(c, "account.name") && ck_config_need(c, "title"));
            ck_config_allow(c, "plugins");
            for (size_t i = 0; i < ck_config_count(c, "folder"); i++) ck_config_textf(c, "", "folder[%zu].path", i);
            ck_config_bool(c, "extra", false);
        }
        ck_config_complain(c, "title", "is already used by %s", "another library");
        PROBLEMS(c, "app.toml: \"account.name\" is missing\n"
                    "app.toml, line 1: \"title\" is already used by another library\n"
                    "app.toml, line 3: \"window.width\" should be a whole number, but is the text \"wide\"\n"
                    "app.toml, line 4: \"window.height\" should be from 100 to 10000, but is 99999\n"
                    "app.toml, line 5: \"window.drak\" is not a setting here. Did you mean \"dark\"?\n"
                    "app.toml, line 6: \"window.opacity\" should be from 0 to 1, but is 1.5\n"
                    "app.toml, line 7: \"window.size\" should be one of small, medium, large, but is \"huge\"\n"
                    "app.toml, line 8: \"window.since\" should be a date, but is only a time of day (18:30)\n"
                    "app.toml, line 9: \"window.ratio\" should be text, but is 2\n"
                    "app.toml, line 12: \"extra\" should be true or false, but is a section\n"
                    "app.toml, line 18: \"folder[1].paht\" is not a setting here. Did you mean \"path\"?");
        CHECK(ck_config_choice(c, "window.size", "tiny HUGE", 0) == 1); /* capitals or not */
        ck_config_free(c);

        c = ck_config_read("a = 1\n[known]\nx = 1\n[unknown]\ny = 1\nz = 2\n[list]\nitems = [1, 2, 3]\nother = [1, 2]\n", "b.toml");
        CHECK(c != NULL);
        if (!c) return;
        ck_config_int(c, "known.x", 0), ck_config_count(c, "list.items"), ck_config_int(c, "list.other[0]", 0);
        PROBLEMS(c, "b.toml, line 1: \"a\" is not a setting this program knows\n" /* a whole section is named once, not every line of it */
                    "b.toml, line 4: the section \"unknown\" is not one this program knows\n"
                    "b.toml, line 9: \"list.other[1]\" is not a setting this program knows");
        ck_config_int(c, "a", 0), ck_config_allow(c, "unknown"), ck_config_count(c, "list.other");
        PROBLEMS(c, "");
        ck_config_free(c);
    }
    CTEST("the older .ini kind") {
        ck_config *c = ck_config_read_ini("; settings\r\n"
                                          "name = John Smith\r\n"
                                          "[paths]\r\n"
                                          "tools = C:\\Tools\\bin\r\n"
                                          "quoted = \"  kept as it is  \"\r\n"
                                          "url = http://example.com/?a=b#c\r\n"
                                          "# another comment\r\n"
                                          "[options]\r\n"
                                          "count = 12\r\n"
                                          "ratio = 0.5\r\n"
                                          "sound = Yes\r\n"
                                          "music = off\r\n"
                                          "version = \"12\"\r\n"
                                          "empty =\r\n"
                                          "[paths]\r\n"
                                          "more = D:\\\r\n",
                                          "old.ini");
        if (!c) printf("  %s\n", ck_error());
        CHECK(c != NULL);
        if (!c) return;
        CHECK_EQ_STR(ck_config_text(c, "name", ""), "John Smith");
        CHECK_EQ_STR(ck_config_text(c, "paths.tools", ""), "C:\\Tools\\bin");
        CHECK_EQ_STR(ck_config_text(c, "paths.quoted", ""), "  kept as it is  ");
        CHECK_EQ_STR(ck_config_text(c, "paths.url", ""), "http://example.com/?a=b#c");
        CHECK_EQ_STR(ck_config_text(c, "paths.more", ""), "D:\\");
        CHECK(ck_config_int(c, "options.count", 0) == 12 && ck_config_num(c, "options.ratio", 0) == 0.5);
        CHECK(ck_config_bool(c, "options.sound", false) && !ck_config_bool(c, "options.music", true));
        CHECK_EQ_STR(ck_config_text(c, "options.version", ""), "12"); /* in quotes: text */
        CHECK_EQ_STR(ck_config_text(c, "options.empty", "x"), "");
        PROBLEMS(c, "");
        ck_config_free(c);
        CHECK(!ck_config_read_ini("a = 1\nno equals here\n", "old.ini"));
        CHECK_EQ_STR(ck_error(), "old.ini, line 2: \"no equals here\" has no = and no value");
        CHECK(!ck_config_read_ini("[a\n", "old.ini") && !ck_config_read_ini("a=1\na=2\n", "old.ini"));
        CHECK_EQ_STR(ck_error(), "old.ini, line 2: \"a\" is there twice: the first time in line 1");
    }
    CTEST("from a file: missing, not text, and written to since") {
        ck_remove_tree(TMP);
        CHECK(ck_make_dirs(TMP));
        CHECK(!ck_config_load(TMP "/none.toml") && ck_missing());
        CHECK(ck_write_file(TMP "/zero.toml", "a = 1\0b = 2", 11) && !ck_config_load(TMP "/zero.toml"));
        CHECK(strstr(ck_error(), "is not a text file") != NULL);
        CHECK(ck_write_file(TMP "/app.toml", "a = 1\nb = \n", 11) && !ck_config_load(TMP "/app.toml"));
        CHECK_EQ_STR(ck_error(), "app.toml, line 2: \"b = \" has nothing after the =");
        CHECK(ck_write_file(TMP "/app.toml", "a = 1\n", 6));
        ck_config *c = ck_config_load(TMP "/app.toml");
        CHECK(c && ck_config_int(c, "a", 0) == 1 && !ck_config_changed(c));
        ck_sleep(0.02);
        CHECK(ck_write_file(TMP "/app.toml", "a = 22\n", 7));
        CHECK(c && ck_config_changed(c));
        ck_config_free(c);
        CHECK(ck_write_file(TMP "/old.ini", "[s]\nk = v w\n", 12));
        c = ck_config_load_ini(TMP "/old.ini");
        CHECK(c != NULL);
        if (c) CHECK_EQ_STR(ck_config_text(c, "s.k", ""), "v w");
        ck_config_free(c);
        ck_remove_tree(TMP);
    }
    CTEST("damaged text of every kind ends in a message, never in a crash") {
        size_t len = strlen(everything);
        uint32_t seed = 7;
        int read = 0;
        for (int round = 0; round < 3000; round++) {
            char *copy = ck_strdup(everything);
            for (int k = 0; k < 1 + round % 3; k++) {
                seed = seed * 1664525u + 1013904223u;
                size_t at = (seed >> 8) % len;
                seed = seed * 1664525u + 1013904223u;
                if (round % 2) copy[at] = "\"'[]{}=.,#\n\\ 0_-:+eTx"[(seed >> 8) % 21];
                else copy[at] = 0; /* cut off here */
            }
            ck_config *c = ck_config_read(copy, "f.toml");
            if (c) read++, free(ck_config_problems(c));
            else CHECK(ck_starts(ck_error(), "f.toml, line "));
            ck_config_free(c);
            free(copy);
        }
        CHECK(read > 0 && read < 3000);
    }
}
CTEST_MAIN()
