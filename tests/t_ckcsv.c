#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckcsv.h"
#include "ckpath.h"

#include <string.h>

#define DIR_NAME "tests/bin/csv_tmp"
#define READ(t, s) ck_csv_read(&(t), (s), strlen(s))

CTEST_SUITE("csv") {
    CTEST("names, rows and looking a column up") {
        ck_csv t = {0};
        CHECK(READ(t, "Name,Price\r\nBread,2.47\r\nMilk,1.09\r\n"));
        CHECK_EQ_INT((int)t.n, 2);
        CHECK_EQ_INT((int)t.cols, 2);
        CHECK_EQ_STR(t.names[1], "Price");
        CHECK_EQ_INT(ck_csv_col(&t, "Price"), 1);
        CHECK_EQ_INT(ck_csv_col(&t, "price"), -1);
        CHECK_EQ_STR(ck_csv_at(&t, 1, 0), "Milk");
        CHECK_EQ_STR(ck_csv_at(&t, 0, ck_csv_col(&t, "Price")), "2.47");
        CHECK_EQ_STR(ck_csv_at(&t, 2, 0), "");
        CHECK_EQ_STR(ck_csv_at(&t, 0, -1), "");
        CHECK_EQ_STR(ck_csv_at(&t, 0, 2), "");
        ck_csv_free(&t);
        CHECK(t.n == 0 && t.cols == 0 && t.rows == NULL);
        CHECK_EQ_INT(ck_csv_col(&t, "Name"), -1);
        CHECK_EQ_STR(ck_csv_at(&t, 0, 0), "");
    }
    CTEST("quotes, line ends of every kind, the UTF-8 mark and empty lines") {
        ck_csv t = {0};
        CHECK(READ(t, "\xef\xbb\xbf" "a,b,c\n\"x, y\",\"say \"\"hi\"\"\",\"two\r\nlines\"\r\n\r\n\n1,,3\r\"q\"tail,\xe5\xa3\xb0,\"\"\nlast"));
        CHECK_EQ_INT((int)t.n, 4);
        CHECK_EQ_STR(t.names[0], "a");
        CHECK_EQ_STR(t.rows[0][0], "x, y");
        CHECK_EQ_STR(t.rows[0][1], "say \"hi\"");
        CHECK_EQ_STR(t.rows[0][2], "two\r\nlines");
        CHECK_EQ_STR(t.rows[1][0], "1");
        CHECK_EQ_STR(t.rows[1][1], "");
        CHECK_EQ_STR(t.rows[1][2], "3");
        CHECK_EQ_STR(t.rows[2][0], "qtail");
        CHECK_EQ_STR(t.rows[2][1], "\xe5\xa3\xb0");
        CHECK_EQ_STR(t.rows[2][2], "");
        CHECK_EQ_STR(t.rows[3][0], "last");
        CHECK_EQ_STR(t.rows[3][2], ""); /* a short line is filled up */
        ck_csv_free(&t);
    }
    CTEST("lines of different lengths, and tables with nothing in them") {
        ck_csv t = {0};
        CHECK(READ(t, "a\n1,2,3\n4,5\n"));
        CHECK_EQ_INT((int)t.cols, 3);
        CHECK_EQ_STR(t.names[2], "");
        CHECK_EQ_STR(t.rows[0][2], "3");
        CHECK_EQ_STR(t.rows[1][2], "");
        CHECK(READ(t, "")); /* reading again frees what was there */
        CHECK(t.n == 0 && t.cols == 0 && t.names == NULL);
        CHECK(READ(t, "\r\n\n"));
        CHECK(t.n == 0 && t.cols == 0);
        CHECK(READ(t, "only names"));
        CHECK(t.n == 0 && t.cols == 1);
        CHECK(READ(t, "a,\n"));
        CHECK_EQ_INT((int)t.cols, 2);
        CHECK(ck_csv_read(&t, "a,b\nc,d", 3)); /* only len bytes are read */
        CHECK(t.n == 0 && t.cols == 2);
        ck_csv_free(&t);
        ck_csv_free(&t);
    }
    CTEST("another sign between the cells") {
        ck_csv t = {.sep = ';'};
        CHECK(READ(t, "Name;Price\nBread;2,47\n\"a;b\";1\n"));
        CHECK_EQ_INT((int)t.cols, 2);
        CHECK_EQ_STR(t.rows[0][1], "2,47");
        CHECK_EQ_STR(t.rows[1][0], "a;b");
        ck_csv_free(&t);
        CHECK_EQ_INT(t.sep, ';');
        t.sep = '\t';
        CHECK(READ(t, "a\tb\n1\t2\n"));
        CHECK_EQ_STR(ck_csv_at(&t, 0, 1), "2");
        ck_csv_free(&t);
    }
    CTEST("a quote that is never closed is refused, with its line") {
        ck_csv t = {0};
        CHECK(!READ(t, "a,b\n1,2\n3,\"open\n4,5\n"));
        CHECK(strstr(ck_error(), "Line 3") != NULL);
        CHECK(t.n == 0 && t.cols == 0 && t.rows == NULL);
        CHECK(!READ(t, "\""));
        CHECK(strstr(ck_error(), "Line 1") != NULL);
    }
    CTEST("writing, and reading it back") {
        ck_text out = {0};
        const char *names[] = {"Name", "Note", "Price"}, *row[] = {"Bread, white", "said \"fresh\"\nyesterday", ""}, *one[] = {""};
        const char *plain[] = {"a b", "\xe5\xa3\xb0", "-1.5"};
        ck_csv_row(&out, names, 3, 0), ck_csv_row(&out, row, 3, 0), ck_csv_row(&out, plain, 3, 0);
        CHECK_EQ_STR(out.p, "Name,Note,Price\r\n\"Bread, white\",\"said \"\"fresh\"\"\nyesterday\",\r\na b,\xe5\xa3\xb0,-1.5\r\n");
        ck_csv t = {0};
        CHECK(ck_csv_read(&t, out.p, out.len));
        CHECK(t.n == 2 && t.cols == 3);
        for (int k = 0; k < 3; k++) {
            CHECK_EQ_STR(t.names[k], names[k]);
            CHECK_EQ_STR(t.rows[0][k], row[k]);
            CHECK_EQ_STR(t.rows[1][k], plain[k]);
        }
        ck_text_clear(&out);
        ck_csv_row(&out, names, 1, 0), ck_csv_row(&out, one, 1, 0), ck_csv_row(&out, names, 0, 0); /* an empty cell alone must not look like an empty line */
        CHECK_EQ_STR(out.p, "Name\r\n\"\"\r\n\r\n");
        CHECK(ck_csv_read(&t, out.p, out.len));
        CHECK(t.n == 1 && t.cols == 1);
        CHECK_EQ_STR(t.rows[0][0], "");
        ck_text_clear(&out);
        const char *semi[] = {"a;b", "c,d"};
        ck_csv_row(&out, semi, 2, ';');
        CHECK_EQ_STR(out.p, "\"a;b\";c,d\r\n");
        ck_text_clear(&out);
        ck_csv_cell(&out, "x\ry", 0);
        CHECK_EQ_STR(out.p, "\"x\ry\"");
        ck_text_free(&out), ck_csv_free(&t);
    }
    CTEST("files") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME));
        ck_csv t = {0};
        CHECK(!ck_csv_load(&t, DIR_NAME "/none.csv"));
        CHECK(ck_missing());
        CHECK(ck_write_file(DIR_NAME "/a.csv", "x,y\n1,2\n", 8));
        CHECK(ck_csv_load(&t, DIR_NAME "/a.csv"));
        CHECK_EQ_STR(ck_csv_at(&t, 0, 1), "2");
        CHECK(ck_write_file(DIR_NAME "/bad.csv", "x\n\"", 3));
        CHECK(!ck_csv_load(&t, DIR_NAME "/bad.csv"));
        CHECK(strstr(ck_error(), "bad.csv") != NULL && strstr(ck_error(), "Line 2") != NULL);
        CHECK(t.n == 0);
        ck_remove_tree(DIR_NAME);
    }
    CTEST("a large table") {
        ck_text out = {0};
        for (int i = 0; i < 20000; i++) ck_addf(&out, "%d,\"row, %d\",%d.5\n", i, i, i);
        ck_csv t = {0};
        CHECK(ck_csv_read(&t, out.p, out.len));
        CHECK(t.n == 19999 && t.cols == 3);
        CHECK_EQ_STR(t.rows[19998][1], "row, 19999");
        ck_text_free(&out), ck_csv_free(&t);
    }
}
CTEST_MAIN()
