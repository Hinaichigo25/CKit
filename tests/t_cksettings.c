#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckparallel.h"
#include "ckpath.h"
#include "cksettings.h"

#include <stdlib.h>
#include <string.h>

#define DIR_NAME "tests/bin/settings_tmp"
#define FILE_NAME DIR_NAME "/deep/app.json"

static char *text_of(const char *path) {
    static char *last;
    free(last);
    return last = ck_read_file(path, NULL);
}

static void one_window(void *ctx, size_t w) {
    (void)ctx;
    ck_settings *s = ck_settings_open(FILE_NAME);
    for (int i = 0; i < 25; i++) {
        char tag[32];
        snprintf(tag, sizeof tag, "%d.%d", (int)w, i);
        ck_settings_list_add(s, "tags", tag, false);
        while (!ck_settings_save(s)) {}
    }
    ck_settings_close(s);
}
CTEST_SUITE("settings") {
    ck_remove_tree(DIR_NAME);
    CTEST("nothing saved yet: every answer is the one given") {
        ck_settings *s = ck_settings_open(FILE_NAME);
        CHECK(ck_settings_ok(s));
        CHECK(ck_settings_bool(s, "loop", true));
        CHECK(!ck_settings_bool(s, "loop", false));
        CHECK_EQ_INT((int)ck_settings_int(s, "w", 1200), 1200);
        CHECK_NEAR(ck_settings_num(s, "sec", 2.5), 2.5, 0);
        CHECK_EQ_STR(ck_settings_text(s, "name", "none"), "none");
        CHECK(ck_settings_text(s, "name", NULL) == NULL);
        ck_list l = {0};
        CHECK(!ck_settings_list(s, "marks", &l));
        CHECK(l.n == 0 && !ck_settings_has(s, "w") && !ck_settings_changed(s));
        CHECK(ck_settings_save(s)); /* nothing to write */
        CHECK(!ck_is_dir(DIR_NAME));
        ck_settings_close(s);
        ck_settings_close(NULL);
    }
    CTEST("set, save into a folder that is not there yet, and read back") {
        ck_settings *s = ck_settings_open(FILE_NAME);
        ck_list marks = {0};
        ck_list_add(&marks, "D:\\Pictures\\a.png"), ck_list_add(&marks, "\xe5\xa3\xb0.jpg");
        ck_settings_set_bool(s, "loop", true), ck_settings_set_int(s, "w", 1600), ck_settings_set_num(s, "sec", 0.1);
        ck_settings_set_text(s, "name", "Say \"hi\""), ck_settings_set_list(s, "marks", &marks);
        CHECK(ck_settings_changed(s));
        CHECK_EQ_INT((int)ck_settings_int(s, "w", 0), 1600); /* before saving too */
        CHECK(ck_settings_save(s));
        CHECK(!ck_settings_changed(s));
        ck_settings_close(s);
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"loop\": true,\n  \"w\": 1600,\n  \"sec\": 0.1,\n  \"name\": \"Say \\\"hi\\\"\",\n  \"marks\": [\n    \"D:\\\\Pictures\\\\a.png\",\n"
                                         "    \"\\u58f0.jpg\"\n  ]\n}\n");
        s = ck_settings_open(FILE_NAME);
        CHECK(ck_settings_ok(s) && ck_settings_has(s, "w"));
        CHECK(ck_settings_bool(s, "loop", false));
        CHECK_EQ_INT((int)ck_settings_int(s, "w", 0), 1600);
        CHECK_NEAR(ck_settings_num(s, "sec", 0), 0.1, 0);
        CHECK_NEAR(ck_settings_num(s, "w", 0), 1600, 0);
        CHECK_EQ_STR(ck_settings_text(s, "name", ""), "Say \"hi\"");
        ck_list back = {0};
        CHECK(ck_settings_list(s, "marks", &back));
        CHECK(back.n == 2);
        CHECK_EQ_STR(back.v[1], "\xe5\xa3\xb0.jpg");
        /* another kind than asked for gives the answer given */
        CHECK_EQ_INT((int)ck_settings_int(s, "name", 7), 7);
        CHECK(ck_settings_bool(s, "w", true));
        CHECK_EQ_STR(ck_settings_text(s, "w", "x"), "x");
        CHECK(!ck_settings_list(s, "name", &back));
        ck_list_free(&marks), ck_list_free(&back), ck_settings_close(s);
    }
    CTEST("setting what is there already writes nothing") {
        ck_settings *s = ck_settings_open(FILE_NAME);
        ck_list marks = {0};
        ck_list_add(&marks, "D:\\Pictures\\a.png"), ck_list_add(&marks, "\xe5\xa3\xb0.jpg");
        ck_settings_set_bool(s, "loop", true), ck_settings_set_int(s, "w", 1600), ck_settings_set_num(s, "sec", 0.1);
        ck_settings_set_text(s, "name", "Say \"hi\""), ck_settings_set_list(s, "marks", &marks), ck_settings_remove(s, "nothing");
        CHECK(!ck_settings_changed(s));
        CHECK(ck_remove(FILE_NAME));
        CHECK(ck_settings_save(s));
        CHECK(!ck_is_file(FILE_NAME));
        ck_settings_set_int(s, "w", 1601);
        CHECK(ck_settings_changed(s));
        CHECK(ck_settings_save(s)); /* the file was gone: what was changed is what it holds now */
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"w\": 1601\n}\n");
        ck_list_free(&marks), ck_settings_close(s);
    }
    CTEST("what the app never asked for stays, and removing") {
        const char *file = "{\"future\": {\"a\": [1, null]}, \"w\": 5, \"old\": true}";
        CHECK(ck_write_file(FILE_NAME, file, strlen(file)));
        ck_settings *s = ck_settings_open(FILE_NAME);
        ck_settings_set_int(s, "w", 6), ck_settings_remove(s, "old"), ck_settings_set_text(s, "new", "");
        CHECK(!ck_settings_has(s, "old"));
        CHECK(ck_settings_save(s));
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"future\": {\n    \"a\": [\n      1,\n      null\n    ]\n  },\n  \"w\": 6,\n  \"new\": \"\"\n}\n");
        ck_settings_close(s);
    }
    CTEST("two windows don't undo each other") {
        CHECK(ck_write_file(FILE_NAME, "{\"a\": 1, \"b\": 1, \"c\": 1}", 24));
        ck_settings *one = ck_settings_open(FILE_NAME), *two = ck_settings_open(FILE_NAME);
        ck_settings_set_int(one, "a", 2), ck_settings_set_int(two, "b", 3), ck_settings_remove(two, "c");
        CHECK(ck_settings_save(one));
        CHECK(ck_settings_save(two));
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"a\": 2,\n  \"b\": 3\n}\n");
        CHECK_EQ_INT((int)ck_settings_int(two, "a", 0), 2); /* saving also took what the other one wrote */
        CHECK_EQ_INT((int)ck_settings_int(one, "b", 0), 1);
        ck_settings_set_int(one, "a", 9); /* not saved */
        CHECK(ck_settings_reload(one));
        CHECK_EQ_INT((int)ck_settings_int(one, "b", 0), 3);
        CHECK_EQ_INT((int)ck_settings_int(one, "a", 0), 9);
        CHECK(!ck_settings_has(one, "c") && ck_settings_changed(one));
        ck_settings_close(one), ck_settings_close(two);
    }
    CTEST("a file that is not settings is kept as .bad") {
        CHECK(ck_write_file(FILE_NAME, "{\"w\": 5,", 8));
        ck_settings *s = ck_settings_open(FILE_NAME);
        CHECK(!ck_settings_ok(s));
        CHECK(strstr(ck_error(), "app.json") != NULL);
        CHECK_EQ_INT((int)ck_settings_int(s, "w", 1), 1);
        CHECK(ck_settings_save(s)); /* nothing changed: the file is left alone */
        CHECK_EQ_STR(text_of(FILE_NAME), "{\"w\": 5,");
        ck_settings_set_int(s, "w", 2);
        CHECK(ck_settings_save(s));
        CHECK(ck_settings_ok(s));
        CHECK_EQ_STR(text_of(FILE_NAME ".bad"), "{\"w\": 5,");
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"w\": 2\n}\n");
        CHECK(ck_write_file(FILE_NAME, "[1, 2]", 6)); /* JSON, but not names and values */
        CHECK(!ck_settings_reload(s));
        CHECK(strstr(ck_error(), "names and values") != NULL);
        CHECK_EQ_INT((int)ck_settings_int(s, "w", 1), 2); /* what was known stays */
        ck_settings_set_bool(s, "x", true);
        CHECK(ck_settings_save(s));
        CHECK_EQ_STR(text_of(FILE_NAME ".bad"), "[1, 2]");
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"w\": 2,\n  \"x\": true\n}\n");
        ck_settings_close(s);
    }
    CTEST("a save that fails keeps the changes") {
        ck_settings *s = ck_settings_open(DIR_NAME "/deep"); /* a folder */
        CHECK(!ck_settings_ok(s));
        ck_settings_set_int(s, "w", 2);
        CHECK(!ck_settings_save(s));
        CHECK(ck_error()[0] != 0);
        CHECK(ck_settings_changed(s));
        CHECK(ck_is_dir(DIR_NAME "/deep"));
        ck_settings_close(s);
    }
    CTEST("a list that two windows add to") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME "/deep") && ck_write_file(FILE_NAME, "{\"hide\": [\"a\", 7, \"B\"]}", 23));
        ck_settings *s = ck_settings_open(FILE_NAME), *t = ck_settings_open(FILE_NAME);
        ck_settings_list_add(s, "hide", "a", false), ck_settings_list_remove(s, "hide", "b", false);
        CHECK(!ck_settings_changed(s)); /* it is there, and that one isn't */
        ck_settings_list_add(s, "hide", "c", false), ck_settings_list_remove(s, "hide", "b", true);
        ck_settings_list_add(t, "hide", "d", false), ck_settings_list_add(t, "new", "x", false);
        CHECK(ck_settings_changed(s) && ck_settings_save(s) && ck_settings_save(t) && !ck_settings_changed(t));
        CHECK_EQ_STR(text_of(FILE_NAME), "{\n  \"hide\": [\n    \"a\",\n    7,\n    \"c\",\n    \"d\"\n  ],\n  \"new\": [\n    \"x\"\n  ]\n}\n");
        ck_settings_list_remove(s, "hide", "a", false); /* then the whole list: what was done to it before does not count */
        ck_list mine = {0}, got = {0};
        ck_list_add(&mine, "c");
        ck_settings_set_list(s, "hide", &mine), ck_settings_list_add(s, "hide", "e", false);
        ck_settings_list_add(t, "hide", "late", false);
        CHECK(ck_settings_save(t));
        CHECK(ck_settings_save(s) && ck_settings_list(s, "hide", &got));
        CHECK(got.n == 2 && !strcmp(got.v[0], "c") && !strcmp(got.v[1], "e"));
        ck_settings_list_add(s, "hide", "f", false), ck_settings_remove(s, "hide");
        CHECK(ck_settings_save(s) && !ck_settings_has(s, "hide"));
        ck_list_free(&mine), ck_list_free(&got), ck_settings_close(s), ck_settings_close(t);
    }
    CTEST("saving from several windows at the same moment loses nothing") {
        ck_remove_tree(DIR_NAME);
        ck_each(4, 4, one_window, NULL);
        ck_settings *s = ck_settings_open(FILE_NAME);
        ck_list all = {0};
        CHECK(ck_settings_list(s, "tags", &all));
        CHECK_EQ_INT(all.n, 100);
        ck_list_free(&all), ck_settings_close(s);
    }
    text_of(FILE_NAME ".none");
    ck_remove_tree(DIR_NAME);
}
CTEST_MAIN()
