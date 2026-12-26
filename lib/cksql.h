/* cksql.h - a database in one file (SQLite), opened safely, with statements kept ready and upgrades that make a
   backup first. Target ckit::sql; it exists when SQLite's two source files are there (see CKIT_SQLITE_DIR in SETUP.md).

       static const char *const steps[] = {
           "CREATE TABLE files (id INTEGER PRIMARY KEY, name TEXT NOT NULL, size INTEGER);",       version 1
           "ALTER TABLE files ADD COLUMN seen INTEGER; CREATE INDEX files_name ON files (name);",  version 2
       };
       ck_sql *db = ck_sql_open("D:\\App\\app.db", NULL);
       if (!db || !ck_sql_upgrade(db, steps, 2)) show(ck_error());

       ck_sql_run(db, "INSERT INTO files (name, size) VALUES (?, ?)", "si", name, (int64_t)size);

       ck_sql_q q;
       for (ck_sql_ask(&q, db, "SELECT name, size FROM files WHERE size > ? ORDER BY name", "i", (int64_t)1000); ck_sql_next(&q);)
           printf("%s %lld\n", ck_sql_text(&q, 0), (long long)ck_sql_int(&q, 1));
       if (!ck_sql_end(&q)) show(ck_error());

   Values go in through the letters after the statement, one for each ?:
       s  text (const char *; NULL puts NULL there)      i  a whole number (int64_t: cast what is smaller)
       d  a number with a point (double)                 b  bytes (const void *, size_t)
       n  NULL, and takes nothing                         t  text with its length (const char *, size_t); it may hold NULs
       v  a value whose kind is known only while running (const ck_sql_value *)
   Never build a statement out of text someone typed: give it as a value.

   Every statement is worked out once and kept ready, so running the same one a thousand times costs the working out
   once. One ck_sql may be used from several threads; a transaction, though, belongs to all of them at once, so give
   each thread that changes things together its own ck_sql. */
#ifndef CKIT_CKSQL_H
#define CKIT_CKSQL_H

#include "base.h"

typedef struct ck_sql ck_sql;
typedef struct {
    bool read_only;  /* never changes the file, and does not make one */
    bool as_it_is;   /* leave how the file is kept as it was made: for a database other programs open too */
    double timeout;  /* seconds to wait while another program has it locked; 0 for 5 */
} ck_sql_how;

/* Opens the file, making it if missing. Unless as_it_is: changes are kept in a log beside the file (app.db-wal), so
   that readers and a writer do not wait for each other and a power cut leaves either the old state or the new; and
   rows that point at other rows are checked (foreign keys). ":memory:" is a database that lives in memory only.
   NULL with ck_error() set if it can't be opened. */
ck_sql *ck_sql_open(const char *path, const ck_sql_how *how);
void ck_sql_close(ck_sql *db); /* nothing happens for NULL */

/* One value for the letter v: kind is one of the other letters, and only what goes with it counts. */
typedef struct {
    char kind;        /* 's', 'i', 'd', 'b', 'n' or 't' */
    int64_t i;
    double d;
    const void *p;    /* for s, t and b */
    size_t len;       /* for t and b */
} ck_sql_value;

/* ---- changing ---- */
bool ck_sql_run(ck_sql *db, const char *sql, const char *types, ...); /* one statement; types may be NULL */
bool ck_sql_script(ck_sql *db, const char *sql);                      /* several, separated by ; and without values */
int64_t ck_sql_new_id(ck_sql *db);  /* the id of the row the last INSERT made */
int64_t ck_sql_changed(ck_sql *db); /* how many rows the last statement changed */

/* All of it or none: what is done between begin and commit is one change, and much faster than a thousand single
   ones. May be used inside another; then rollback only takes back the inner one. */
bool ck_sql_begin(ck_sql *db);
bool ck_sql_commit(ck_sql *db);
void ck_sql_rollback(ck_sql *db);

/* ---- asking ---- */
typedef struct {
    ck_sql *db;
    void *st;
    bool ok, kept; /* ok: false after something went wrong */
} ck_sql_q;
/* Begins a question. Always followed by ck_sql_end, also when this gave false or the rows were not all read. */
bool ck_sql_ask(ck_sql_q *q, ck_sql *db, const char *sql, const char *types, ...);
bool ck_sql_next(ck_sql_q *q); /* true while there is a row */
bool ck_sql_end(ck_sql_q *q);  /* false with ck_error() set if anything went wrong since ck_sql_ask */
/* What is in a column of the row, counted from 0. Text and bytes are good until the next ck_sql_next or ck_sql_end. */
bool ck_sql_null(ck_sql_q *q, int col);
const char *ck_sql_text(ck_sql_q *q, int col);              /* "" for NULL */
const char *ck_sql_text_len(ck_sql_q *q, int col, size_t *len); /* the same, with its bytes counted: for text that may hold a NUL */
char *ck_sql_text_copy(ck_sql_q *q, int col);               /* caller frees; NULL for NULL */
int64_t ck_sql_int(ck_sql_q *q, int col);                   /* 0 for NULL */
double ck_sql_double(ck_sql_q *q, int col);                 /* 0 for NULL */
const void *ck_sql_bytes(ck_sql_q *q, int col, size_t *len);
/* One value of the first row. True if there was a row and the value was not NULL; false also when something went
   wrong, and then ck_error() is not "". */
bool ck_sql_one_int(ck_sql *db, int64_t *out, const char *sql, const char *types, ...);
bool ck_sql_one_text(ck_sql *db, char **out, const char *sql, const char *types, ...); /* caller frees */

/* ---- upgrades, backups, health ---- */
/* Brings the database to version count: steps[0] makes version 1 out of an empty file, steps[1] version 2 out of 1,
   and so on. Steps that were shipped never change again; what is new is a new step. Each step happens whole or not at
   all. Before the first step on a database that already holds something, a copy is made beside it: "app.db.v1.bak"
   for one that was at version 1. A database from a newer program (a higher version) is refused and left untouched. */
bool ck_sql_upgrade(ck_sql *db, const char *const *steps, int count);
int ck_sql_version(ck_sql *db);              /* 0 for a new file; -1 if it can't be read */
bool ck_sql_set_version(ck_sql *db, int v);  /* for a database from before the program counted versions */
/* A copy of the whole database into another file, while it is in use; the copy is complete or not there. */
bool ck_sql_backup(ck_sql *db, const char *to);
bool ck_sql_check(ck_sql *db); /* reads all of it: false with ck_error() saying what is damaged */
/* SQLite's own handle (sqlite3 *), for what is not here. */
void *ck_sql_handle(ck_sql *db);

#endif
