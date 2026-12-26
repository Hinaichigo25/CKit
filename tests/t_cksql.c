#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cksql.h"
#include "ckpath.h"
#include "ckthread.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>

#include "sqlite3.h"

#define DIR_NAME "tests\\bin\\sql_tmp"
#define DB DIR_NAME "\\caf\xc3\xa9 \xe6\x97\xa5.db"

static int64_t one(ck_sql *db, const char *sql) {
    int64_t v = -999;
    ck_sql_one_int(db, &v, sql, NULL);
    return v;
}
static void writer(void *ctx) {
    ck_sql *db = ck_sql_open(DB, NULL); /* a thread that changes things together has its own */
    bool ok = db != NULL;
    for (int i = 0; ok && i < 50; i++) {
        ok = ck_sql_begin(db);
        for (int k = 0; ok && k < 4; k++) ok = ck_sql_run(db, "INSERT INTO t (name, n) VALUES (?, ?)", "si", "from a thread", (int64_t)k);
        ok = ok && ck_sql_commit(db);
    }
    if (!ok) printf("  writer: %s\n", ck_error());
    *(bool *)ctx = ok;
    ck_sql_close(db);
}
static void reader(void *ctx) {
    ck_sql *db = ctx; /* one ck_sql shared for asking */
    for (int i = 0; i < 300; i++) {
        ck_sql_q q;
        for (ck_sql_ask(&q, db, "SELECT name, n FROM t WHERE n >= ? LIMIT 20", "i", (int64_t)(i % 3)); ck_sql_next(&q);) (void)ck_sql_text(&q, 0);
        if (!ck_sql_end(&q)) printf("  reader: %s\n", ck_error());
    }
}

CTEST_SUITE("a database in a file") {
    CTEST("opening: what is there, what is not, and what is no database") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME));
        CHECK(!ck_sql_open(DIR_NAME "\\none.db", &(ck_sql_how){.read_only = true}));
        CHECK(ck_starts(ck_error(), "Can't open the database " DIR_NAME "\\none.db: "));
        CHECK(!ck_is_file(DIR_NAME "\\none.db"));
        CHECK(!ck_sql_open(DIR_NAME "\\no such folder\\a.db", NULL) && ck_error()[0]);
        CHECK(ck_write_file(DIR_NAME "\\text.db", "this is a letter, and long enough to be read as the start of a file, not a database at all........", 100));
        CHECK(!ck_sql_open(DIR_NAME "\\text.db", NULL));
        CHECK(strstr(ck_error(), "not a database") != NULL);
        ck_sql_close(NULL);

        ck_sql *db = ck_sql_open(DB, NULL); /* a name that is not ASCII */
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_is_file(DB) && ck_sql_handle(db) != NULL);
        char *mode = NULL;
        CHECK(ck_sql_one_text(db, &mode, "PRAGMA journal_mode", NULL));
        CHECK_EQ_STR(mode, "wal");
        free(mode);
        CHECK_EQ_INT(one(db, "PRAGMA foreign_keys"), 1);
        CHECK_EQ_INT(one(db, "PRAGMA synchronous"), 1);
        CHECK_EQ_INT(ck_sql_version(db), 0);
        ck_sql_close(db);

        db = ck_sql_open(DIR_NAME "\\old.db", &(ck_sql_how){.as_it_is = true});
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_one_text(db, &mode, "PRAGMA journal_mode", NULL));
        CHECK_EQ_STR(mode, "delete"); /* as SQLite makes them by itself */
        free(mode);
        CHECK_EQ_INT(one(db, "PRAGMA foreign_keys"), 0);
        ck_sql_close(db);
    }
    CTEST("values in and out") {
        ck_sql *db = ck_sql_open(":memory:", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT, n INTEGER, x REAL, data BLOB); CREATE INDEX t_n ON t (n);"));
        const unsigned char bytes[] = {0, 1, 2, 0, 255, 254};
        CHECK(ck_sql_run(db, "INSERT INTO t (name, n, x, data) VALUES (?, ?, ?, ?)", "sidb", "caf\xc3\xa9 \xf0\x9f\x8e\xb5", (int64_t)-9007199254740993, 0.1, bytes, sizeof bytes));
        CHECK_EQ_INT(ck_sql_new_id(db), 1);
        CHECK(ck_sql_run(db, "INSERT INTO t (name, n, x, data) VALUES (?, ?, ?, ?)", "snnb", NULL, NULL, (size_t)0));
        CHECK_EQ_INT(ck_sql_new_id(db), 2);
        CHECK(ck_sql_run(db, "INSERT INTO t (name) VALUES ('Robert''); DROP TABLE t;--')", NULL));
        CHECK(ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "s", "x'); DROP TABLE t;--")); /* a value is only ever a value */
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 4);

        ck_sql_q q;
        int rows = 0;
        for (ck_sql_ask(&q, db, "SELECT name, n, x, data, id FROM t WHERE id <= ? ORDER BY id", "i", (int64_t)2); ck_sql_next(&q); rows++) {
            size_t len = 99;
            const void *p = ck_sql_bytes(&q, 3, &len);
            if (rows == 0) {
                CHECK_EQ_STR(ck_sql_text(&q, 0), "caf\xc3\xa9 \xf0\x9f\x8e\xb5");
                CHECK(ck_sql_int(&q, 1) == -9007199254740993 && ck_sql_double(&q, 2) == 0.1 && !ck_sql_null(&q, 0));
                CHECK(len == sizeof bytes && !memcmp(p, bytes, len));
                char *copy = ck_sql_text_copy(&q, 0);
                CHECK_EQ_STR(copy, "caf\xc3\xa9 \xf0\x9f\x8e\xb5");
                free(copy);
            } else {
                CHECK(ck_sql_null(&q, 0) && ck_sql_null(&q, 1) && !ck_sql_text(&q, 0)[0] && !ck_sql_text_copy(&q, 0));
                CHECK(ck_sql_int(&q, 1) == 0 && ck_sql_double(&q, 2) == 0 && len == 0 && !ck_sql_null(&q, 3));
            }
        }
        CHECK(ck_sql_end(&q) && rows == 2);

        CHECK(ck_sql_run(db, "UPDATE t SET n = 5 WHERE id > ?", "i", (int64_t)1));
        CHECK_EQ_INT(ck_sql_changed(db), 3);
        int64_t v = 7;
        char *text = NULL;
        CHECK(!ck_sql_one_int(db, &v, "SELECT n FROM t WHERE id = 99", NULL) && v == 7 && !ck_error()[0]); /* no row: no error either */
        CHECK(!ck_sql_one_text(db, &text, "SELECT name FROM t WHERE id = 2", NULL) && !text && !ck_error()[0]); /* NULL */
        /* what went wrong is said, both when the statement is no good and when it fails as it runs */
        CHECK(!ck_sql_one_int(db, &v, "SELECT x FROM nope", NULL) && v == 7 && strstr(ck_error(), "no such table") != NULL);
        CHECK(!ck_sql_one_text(db, &text, "SELECT x FROM nope", NULL) && !text && strstr(ck_error(), "no such table") != NULL);
        CHECK(!ck_sql_one_int(db, &v, "SELECT abs(?)", "i", INT64_MIN) && v == 7 && strstr(ck_error(), "integer overflow") != NULL);
        CHECK(ck_sql_run(db, "CREATE VIRTUAL TABLE f USING fts5(x)", NULL));
        CHECK(!ck_sql_one_text(db, &text, "SELECT x FROM f WHERE f MATCH ?", "s", "\"open") && !text && ck_error()[0]);
        CHECK(ck_sql_one_text(db, &text, "SELECT name FROM t WHERE id = ?", "i", (int64_t)4));
        CHECK_EQ_STR(text, "x'); DROP TABLE t;--");
        free(text);
        ck_sql_close(db);
    }
    CTEST("mistakes say what and where") {
        ck_sql *db = ck_sql_open(":memory:", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT NOT NULL UNIQUE, n INTEGER); CREATE TABLE kid (t INTEGER REFERENCES t (id));"));
        CHECK(!ck_sql_run(db, "SELEKT 1", NULL));
        CHECK_EQ_STR(ck_error(), "Can't run on :memory:: near \"SELEKT\": syntax error (SELEKT 1)");
        CHECK(!ck_sql_run(db, "INSERT INTO missing VALUES (1)", NULL) && strstr(ck_error(), "no such table: missing"));
        CHECK(!ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "s", NULL) && strstr(ck_error(), "NOT NULL constraint failed: t.name"));
        CHECK(ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "s", "a"));
        CHECK(!ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "s", "a") && strstr(ck_error(), "UNIQUE constraint failed: t.name"));
        CHECK(!ck_sql_run(db, "INSERT INTO kid VALUES (99)", NULL) && strstr(ck_error(), "FOREIGN KEY constraint failed")); /* checked, unlike plain SQLite */
        CHECK(!ck_sql_run(db, "INSERT INTO t (name, n) VALUES (?, ?)", "s", "b") && strstr(ck_error(), "has 2 ? but 1 values were given"));
        CHECK(!ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "si", "b", (int64_t)1) && strstr(ck_error(), "has 1 ? but 2 values"));
        CHECK(!ck_sql_run(db, "INSERT INTO t (name) VALUES (?)", "q", "b") && strstr(ck_error(), "'q' is no kind of value"));
        CHECK(!ck_sql_run(db, "   ", NULL) && strstr(ck_error(), "there is no statement"));
        CHECK(!ck_sql_script(db, "INSERT INTO t (name) VALUES ('c'); BROKEN;") && strstr(ck_error(), "syntax error"));
        ck_sql_q q;
        CHECK(!ck_sql_ask(&q, db, "SELECT nope FROM t", NULL) && !ck_sql_next(&q) && !ck_sql_end(&q)); /* the usual loop is safe on a failed ask */
        CHECK(strstr(ck_error(), "no such column: nope") != NULL);
        char *lines = ck_format("SELECT\n  1 FROM\tmissing_%0200d", 7); /* a long statement is cut, and its line breaks taken out */
        CHECK(!ck_sql_run(db, lines, NULL) && strstr(ck_error(), "(SELECT   1 FROM missing_0") && ck_ends(ck_error(), "...)") && strlen(ck_error()) < 350);
        free(lines);
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 2);
        CHECK(!ck_sql_commit(db) && strstr(ck_error(), "nothing was begun"));
        ck_sql_rollback(db); /* nothing begun: nothing happens */
        ck_sql_close(db);
    }
    CTEST("all or nothing, also inside each other") {
        ck_sql *db = ck_sql_open(":memory:", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (name TEXT UNIQUE)"));
        CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('kept')", NULL) && ck_sql_commit(db));
        CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('gone')", NULL));
        CHECK(!ck_sql_run(db, "INSERT INTO t VALUES ('kept')", NULL));
        ck_sql_rollback(db);
        CHECK(strstr(ck_error(), "UNIQUE constraint failed") != NULL); /* rollback keeps what the failure said */
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 1);

        CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('outer')", NULL));
        CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('inner, taken back')", NULL));
        ck_sql_rollback(db);
        CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('inner, kept')", NULL) && ck_sql_commit(db));
        CHECK(ck_sql_commit(db));
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 3);
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t WHERE name LIKE '%taken back'"), 0);
        CHECK(ck_sql_begin(db) && ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t VALUES ('x')", NULL) && ck_sql_commit(db));
        ck_sql_rollback(db); /* the outer one takes the inner one's work with it */
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 3);
        ck_sql_close(db);
    }
    CTEST("statements are kept ready, more of them than fit, and the same one twice at a time") {
        ck_sql *db = ck_sql_open(":memory:", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (n INTEGER)"));
        CHECK(ck_sql_begin(db));
        for (int i = 0; i < 1000; i++) CHECK(ck_sql_run(db, "INSERT INTO t VALUES (?)", "i", (int64_t)i));
        CHECK(ck_sql_commit(db));
        int64_t sum = 0;
        for (int i = 0; i < 300; i++) { /* 300 different texts: old ones make room */
            char *sql = ck_format("SELECT n + %d FROM t WHERE n = ?", i);
            int64_t v = 0;
            CHECK(ck_sql_one_int(db, &v, sql, "i", (int64_t)1));
            sum += v;
            free(sql);
        }
        CHECK_EQ_INT(sum, 300 + 299 * 300 / 2);
        ck_sql_q a, b; /* the same question, asked again while the first is still being read */
        int pairs = 0;
        for (ck_sql_ask(&a, db, "SELECT n FROM t WHERE n < ? ORDER BY n", "i", (int64_t)3); ck_sql_next(&a);) {
            for (ck_sql_ask(&b, db, "SELECT n FROM t WHERE n < ? ORDER BY n", "i", (int64_t)2); ck_sql_next(&b);) pairs += (int)(ck_sql_int(&a, 0) * 10 + ck_sql_int(&b, 0)) >= 0;
            CHECK(ck_sql_end(&b));
        }
        CHECK(ck_sql_end(&a) && pairs == 6);
        ck_sql_q many[80]; /* more open at once than are kept */
        for (int i = 0; i < 80; i++) CHECK(ck_sql_ask(&many[i], db, "SELECT n FROM t WHERE n = ?", "i", (int64_t)i) && ck_sql_next(&many[i]) && ck_sql_int(&many[i], 0) == i);
        for (int i = 0; i < 80; i++) CHECK(ck_sql_end(&many[i]));
        CHECK(ck_sql_ask(&a, db, "SELECT n FROM t", NULL) && ck_sql_next(&a));
        CHECK(ck_sql_end(&a)); /* left before the last row */
        CHECK(ck_sql_script(db, "DROP TABLE t; CREATE TABLE t (n INTEGER, more TEXT)")); /* a kept statement follows the change */
        CHECK(ck_sql_run(db, "INSERT INTO t VALUES (?)", "i", (int64_t)1) == false);
        CHECK(ck_sql_run(db, "INSERT INTO t (n) VALUES (?)", "i", (int64_t)1) && one(db, "SELECT count(*) FROM t") == 1);

        double t0 = ck_seconds();
        CHECK(ck_sql_begin(db));
        for (int i = 0; i < 200000; i++) ck_sql_run(db, "INSERT INTO t (n, more) VALUES (?, ?)", "is", (int64_t)i, "some text");
        CHECK(ck_sql_commit(db));
        double put = ck_seconds() - t0;
        t0 = ck_seconds();
        sum = 0;
        for (int i = 0; i < 200000; i++) {
            int64_t v;
            if (ck_sql_one_int(db, &v, "SELECT n FROM t WHERE rowid = ?", "i", (int64_t)i + 2)) sum += v;
        }
        printf("  200,000 rows put in: %.0f ms; 200,000 single questions: %.0f ms\n", put * 1e3, (ck_seconds() - t0) * 1e3);
        CHECK(sum == 199999ll * 200000 / 2);
        ck_sql_close(db);
    }
    CTEST("upgrades: step by step, a copy first, and never downwards") {
        static const char *const v1[] = {"CREATE TABLE files (id INTEGER PRIMARY KEY, name TEXT NOT NULL);"};
        static const char *const v3[] = {"CREATE TABLE files (id INTEGER PRIMARY KEY, name TEXT NOT NULL);",
                                         "ALTER TABLE files ADD COLUMN size INTEGER; CREATE INDEX files_name ON files (name);",
                                         "CREATE TABLE tags (file INTEGER REFERENCES files (id), tag TEXT); UPDATE files SET size = length(name);"};
        static const char *const bad[] = {"CREATE TABLE files (id INTEGER PRIMARY KEY, name TEXT NOT NULL);",
                                          "ALTER TABLE files ADD COLUMN size INTEGER; CREATE INDEX files_name ON files (name);",
                                          "CREATE TABLE tags (file INTEGER, tag TEXT); INSERT INTO tags VALUES (1, 'x'); UPDATE no_such_table SET a = 1;", "CREATE TABLE never (a);"};
#define UP DIR_NAME "\\up.db"
        ck_sql *db = ck_sql_open(UP, NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_upgrade(db, v1, 1) && ck_sql_version(db) == 1);
        CHECK(!ck_is_file(UP ".v0.bak")); /* nothing to lose in a new file */
        CHECK(ck_sql_run(db, "INSERT INTO files (name) VALUES (?)", "s", "song.mp3"));
        CHECK(ck_sql_upgrade(db, v1, 1)); /* already there */
        ck_sql_close(db);

        db = ck_sql_open(UP, NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(!ck_sql_upgrade(db, bad, 4)); /* its third step fails */
        CHECK_EQ_STR(ck_error(), "Upgrading up.db to version 3 failed; it is still at version 2. Can't run on up.db: no such table: no_such_table (CREATE TABLE tags (file INTEGER, tag TEXT); INSERT INTO tags VALUES (1, 'x'); UPDATE no_such_ta...)");
        CHECK_EQ_INT(ck_sql_version(db), 2);
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM sqlite_master WHERE name IN ('tags', 'never')"), 0); /* the failed step left nothing */
        CHECK(ck_is_file(UP ".v1.bak"));
        CHECK(ck_sql_upgrade(db, v3, 3) && ck_sql_version(db) == 3);
        CHECK(ck_is_file(UP ".v2.bak"));
        CHECK_EQ_INT(one(db, "SELECT size FROM files WHERE name = 'song.mp3'"), 8);
        CHECK(!ck_sql_upgrade(db, v1, 1));
        CHECK_EQ_STR(ck_error(), "The database up.db was made by a newer version of this program (it is at version 3, this program knows 1)");
        CHECK(ck_sql_begin(db) && !ck_sql_upgrade(db, bad, 4) && strstr(ck_error(), "inside a transaction"));
        ck_sql_rollback(db);
        ck_sql_close(db);

        db = ck_sql_open(UP ".v1.bak", &(ck_sql_how){.read_only = true}); /* the copy is the database as it was */
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_version(db) == 1 && one(db, "SELECT count(*) FROM files") == 1 && ck_sql_check(db));
        CHECK(!ck_sql_run(db, "DELETE FROM files", NULL) && strstr(ck_error(), "readonly"));
        ck_sql_close(db);

        db = ck_sql_open(DIR_NAME "\\before.db", NULL); /* a database from before versions were counted */
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE files (id INTEGER PRIMARY KEY, name TEXT NOT NULL); INSERT INTO files (name) VALUES ('old');"));
        CHECK(ck_sql_set_version(db, 1) && ck_sql_upgrade(db, v3, 3) && one(db, "SELECT size FROM files") == 3);
        ck_sql_close(db);
    }
    CTEST("a copy while it is in use, and telling a damaged file") {
        ck_sql *db = ck_sql_open(DIR_NAME "\\big.db", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT, n INTEGER); CREATE INDEX t_n ON t (n);"));
        CHECK(ck_sql_begin(db));
        for (int i = 0; i < 20000; i++) ck_sql_run(db, "INSERT INTO t (name, n) VALUES (?, ?)", "si", "a name that fills the pages of the file a little", (int64_t)i);
        CHECK(ck_sql_commit(db));
        CHECK(ck_sql_check(db));
        CHECK(ck_sql_backup(db, DIR_NAME "\\copy.db") && !ck_is_file(DIR_NAME "\\copy.db.tmp"));
        CHECK(ck_write_file(DIR_NAME "\\copy2.db", "old", 3) && ck_sql_backup(db, DIR_NAME "\\copy2.db")); /* replaces */
        CHECK(!ck_sql_backup(db, DIR_NAME "\\no such folder\\copy.db") && strstr(ck_error(), "Can't copy the database big.db to "));
        ck_sql_close(db);

        db = ck_sql_open(DIR_NAME "\\copy.db", NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(one(db, "SELECT count(*) FROM t") == 20000 && ck_sql_check(db));
        ck_sql_close(db);
        size_t len = 0;
        char *raw = ck_read_file(DIR_NAME "\\copy2.db", &len);
        CHECK(raw && len > 400000);
        if (raw) {
            memset(raw + len / 2, 0x5A, 30000); /* the middle of the file overwritten */
            CHECK(ck_write_file(DIR_NAME "\\hurt.db", raw, len));
            free(raw);
            db = ck_sql_open(DIR_NAME "\\hurt.db", &(ck_sql_how){.as_it_is = true});
            CHECK(db != NULL);
            if (db) {
                CHECK(!ck_sql_check(db));
                CHECK(ck_starts(ck_error(), "The database hurt.db is damaged: "));
                printf("  %.*s\n", 150, ck_error());
                ck_sql_close(db);
            }
        }
        db = ck_sql_open(DIR_NAME "\\orphan.db", &(ck_sql_how){.as_it_is = true}); /* made without the check ... */
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE owner (id INTEGER PRIMARY KEY); CREATE TABLE thing (owner INTEGER REFERENCES owner (id)); INSERT INTO thing VALUES (5);"));
        CHECK(!ck_sql_check(db)); /* ... and found by it */
        CHECK_EQ_STR(ck_error(), "The database orphan.db is damaged: a row of thing points at a row of owner that is not there");
        ck_sql_close(db);
    }
    CTEST("several threads, and a second program that has it locked") {
        ck_sql *db = ck_sql_open(DB, NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE t (id INTEGER PRIMARY KEY, name TEXT, n INTEGER)"));
        bool ok[4] = {0};
        ck_thread *w[4], *r[4];
        for (int i = 0; i < 4; i++) w[i] = ck_thread_start(writer, &ok[i], 0), r[i] = ck_thread_start(reader, db, 0);
        for (int i = 0; i < 4; i++) ck_thread_join(w[i]), ck_thread_join(r[i]);
        CHECK(ok[0] && ok[1] && ok[2] && ok[3]);
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM t"), 800);

        ck_sql *other = ck_sql_open(DB, &(ck_sql_how){.timeout = 0.3});
        CHECK(other != NULL);
        if (other) {
            CHECK(ck_sql_begin(db) && ck_sql_run(db, "INSERT INTO t (n) VALUES (1)", NULL));
            CHECK_EQ_INT(one(other, "SELECT count(*) FROM t"), 800); /* readers go on, and see the state before */
            double t0 = ck_seconds();
            CHECK(!ck_sql_run(other, "INSERT INTO t (n) VALUES (2)", NULL)); /* waits its time, then says so */
            CHECK(ck_seconds() - t0 >= 0.25 && strstr(ck_error(), "locked") != NULL);
            CHECK(ck_sql_commit(db) && ck_sql_run(other, "INSERT INTO t (n) VALUES (2)", NULL));
            ck_sql_close(other);
        }
        ck_sql_close(db);
        ck_remove_tree(DIR_NAME);
    }
    CTEST("text with a length, and values whose kind is known only now") {
        CHECK(ck_make_dirs(DIR_NAME));
        ck_sql *db = ck_sql_open(DB, NULL);
        CHECK(db != NULL);
        if (!db) return;
        CHECK(ck_sql_script(db, "CREATE TABLE v (a, b)"));
        CHECK(ck_sql_run(db, "INSERT INTO v VALUES (?, ?)", "tt", "a\0b", (size_t)3, (const char *)NULL, (size_t)0));
        ck_sql_value vals[] = {{.kind = 's', .p = "word"}, {.kind = 'i', .i = -5}, {.kind = 'd', .d = 0.5}, {.kind = 'b', .p = "\0\1", .len = 2}, {.kind = 'n'}, {.kind = 't', .p = "xyz", .len = 2}, {.kind = 's'}};
        static const char *const kinds[] = {"text", "integer", "real", "blob", "null", "text", "null"};
        for (size_t i = 0; i < 7; i++) CHECK(ck_sql_run(db, "INSERT INTO v VALUES (?, ?)", "vs", &vals[i], kinds[i]));
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM v WHERE typeof(a) = b"), 7);
        CHECK_EQ_INT(one(db, "SELECT count(*) FROM v WHERE a = 'xy' OR a = -5 OR a = 0.5 OR a = 'word' OR a = x'0001'"), 5);
        CHECK(!ck_sql_run(db, "INSERT INTO v VALUES (?, 1)", "v", &(ck_sql_value){0}) && strstr(ck_error(), "value 1 has no kind"));
        ck_sql_q q = {0};
        CHECK(ck_sql_ask(&q, db, "SELECT a, b, NULL, 12 FROM v LIMIT 1", NULL));
        CHECK(ck_sql_next(&q));
        size_t n = 9;
        const char *s = ck_sql_text_len(&q, 0, &n);
        CHECK(n == 3 && !memcmp(s, "a\0b", 3));
        CHECK(!ck_sql_text_len(&q, 1, &n)[0] && n == 0);
        CHECK(!ck_sql_text_len(&q, 2, &n)[0] && n == 0);
        CHECK(!strcmp(ck_sql_text_len(&q, 3, &n), "12") && n == 2);
        ck_sql_end(&q), ck_sql_close(db);
        ck_remove_tree(DIR_NAME);
    }
}

int main(int argc, char **argv) {
    int failed = ctest_run_all(argc, argv);
    sqlite3_shutdown(); /* SQLite keeps a little memory for as long as the program runs: given back for the memory check */
    return failed;
}
