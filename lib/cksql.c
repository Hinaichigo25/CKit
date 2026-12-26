/* cksql.c - see cksql.h. */
#define __USE_MINGW_ANSI_STDIO 1
#include "cksql.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ckpath.h"
#include "ckthread.h"
#include "sqlite3.h"

enum { READY = 64 }; /* statements kept worked out; a program rarely has more different ones in use at a time */
typedef struct {
    sqlite3_stmt *st;
    char *sql;
    uint64_t hash, used; /* used: when it was last taken, to know the one to let go */
    bool busy;           /* someone is reading rows from it */
} ready;
struct ck_sql {
    sqlite3 *c;
    char *path;
    ck_lock lock; /* for what is below */
    ready kept[READY];
    uint64_t clock;
    int depth; /* transactions inside each other */
};

/* "Can't <what> <file>: <SQLite's words>", with the statement's beginning if there is one. */
static bool fail(ck_sql *db, const char *what, const char *sql) {
    char start[100] = "";
    if (sql) {
        while (*sql == ' ' || *sql == '\n' || *sql == '\t' || *sql == '\r') sql++;
        ck_copy(start, sizeof start - 4, sql);
        for (char *p = start; *p; p++)
            if (*p == '\n' || *p == '\r' || *p == '\t') *p = ' ';
        if (strlen(sql) > strlen(start)) strcat(start, "...");
    }
    const char *why = sqlite3_errmsg(db->c);
    return sql ? ck_fail("Can't %s %s: %s (%s)", what, ck_name(db->path), why, start) : ck_fail("Can't %s %s: %s", what, ck_name(db->path), why);
}

ck_sql *ck_sql_open(const char *path, const ck_sql_how *how) {
    static const ck_sql_how plain;
    if (!how) how = &plain;
    sqlite3 *c = NULL;
    int flags = (how->read_only ? SQLITE_OPEN_READONLY : SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE) | SQLITE_OPEN_FULLMUTEX;
    int rc = sqlite3_open_v2(path, &c, flags, NULL); /* SQLite takes UTF-8, and long paths */
    if (rc != SQLITE_OK) {
        ck_fail("Can't open the database %s: %s", path, c ? sqlite3_errmsg(c) : sqlite3_errstr(rc));
        sqlite3_close_v2(c);
        return NULL;
    }
    ck_sql *db = ck_calloc(1, sizeof *db);
    db->c = c, db->path = ck_strdup(path);
    sqlite3_extended_result_codes(c, 1);
    sqlite3_busy_timeout(c, (int)((how->timeout > 0 ? how->timeout : 5) * 1000));
    /* The first read is where a file that is no database, or one that is locked for good, shows itself. */
    bool ok = sqlite3_exec(c, "SELECT count(*) FROM sqlite_master", NULL, NULL, NULL) == SQLITE_OK;
    if (ok && !how->as_it_is) {
        ok = sqlite3_exec(c, "PRAGMA foreign_keys = ON", NULL, NULL, NULL) == SQLITE_OK;
        /* The log beside the file. A database on a drive that can't share memory stays as it is: that is no failure. */
        if (ok && !how->read_only && strcmp(path, ":memory:")) sqlite3_exec(c, "PRAGMA journal_mode = WAL; PRAGMA synchronous = NORMAL", NULL, NULL, NULL);
    }
    if (!ok) {
        ck_fail("Can't open the database %s: %s", path, sqlite3_errmsg(c));
        ck_sql_close(db);
        return NULL;
    }
    return db;
}
void ck_sql_close(ck_sql *db) {
    if (!db) return;
    for (int i = 0; i < READY; i++) sqlite3_finalize(db->kept[i].st), free(db->kept[i].sql);
    if (sqlite3_close(db->c) != SQLITE_OK) sqlite3_close_v2(db->c); /* a question never ended: closed when it is */
    free(db->path), free(db);
}
void *ck_sql_handle(ck_sql *db) { return db->c; }

/* ---- statements kept ready ---- */
static uint64_t hash_of(const char *s) {
    uint64_t h = 1469598103934665603ull;
    for (; *s; s++) h = (h ^ (unsigned char)*s) * 1099511628211ull;
    return h | 1;
}
/* The statement for this text: one that is kept, or a new one, which is kept if there is room or something older
   can go. *kept false means it is the caller's alone and to be finalized. NULL with ck_error set if it is not SQL. */
static sqlite3_stmt *take(ck_sql *db, const char *sql, bool *kept) {
    uint64_t h = hash_of(sql);
    int spot = -1;
    *kept = false;
    ck_lock_take(&db->lock);
    for (int i = 0; i < READY; i++) {
        ready *r = &db->kept[i];
        if (r->hash == h && !r->busy && !strcmp(r->sql, sql)) {
            r->busy = *kept = true, r->used = ++db->clock;
            ck_lock_give(&db->lock);
            return r->st;
        }
        if (r->busy) continue;
        if (spot < 0 || (db->kept[spot].st && (!r->st || r->used < db->kept[spot].used))) spot = i; /* an empty one, else the oldest */
    }
    sqlite3_stmt *st = NULL;
    if (sqlite3_prepare_v3(db->c, sql, -1, SQLITE_PREPARE_PERSISTENT, &st, NULL) != SQLITE_OK || !st) {
        if (!st && sqlite3_errcode(db->c) == SQLITE_OK) ck_fail("Can't run on %s: there is no statement in the text", ck_name(db->path));
        else fail(db, "run on", sql);
        sqlite3_finalize(st), st = NULL;
    } else if (spot >= 0) {
        ready *r = &db->kept[spot];
        sqlite3_finalize(r->st), free(r->sql);
        *r = (ready){st, ck_strdup(sql), h, ++db->clock, true};
        *kept = true;
    }
    ck_lock_give(&db->lock);
    return st;
}
static void give(ck_sql *db, sqlite3_stmt *st, bool kept) {
    if (!st) return;
    if (!kept) {
        sqlite3_finalize(st);
        return;
    }
    sqlite3_reset(st), sqlite3_clear_bindings(st); /* lets go of its lock on the file, and of the texts it was given */
    ck_lock_take(&db->lock);
    for (int i = 0; i < READY; i++)
        if (db->kept[i].st == st) db->kept[i].busy = false;
    ck_lock_give(&db->lock);
}
static int bind_text(sqlite3_stmt *st, int at, const char *s, size_t len) {
    return sqlite3_bind_text64(st, at, s ? s : "", len, SQLITE_TRANSIENT, SQLITE_UTF8);
}
static bool bind(ck_sql *db, sqlite3_stmt *st, const char *sql, const char *types, va_list ap) {
    int at = 1, rc = SQLITE_OK, given = 0;
    for (const char *t = types ? types : ""; *t; t++) given++;
    if (given != sqlite3_bind_parameter_count(st))
        return ck_fail("Can't run on %s: the statement has %d ? but %d values were given (%.60s)", ck_name(db->path), sqlite3_bind_parameter_count(st), given, sql);
    for (const char *t = types ? types : ""; *t && rc == SQLITE_OK; t++, at++) {
        switch (*t) {
        case 's': {
            const char *s = va_arg(ap, const char *);
            rc = s ? sqlite3_bind_text(st, at, s, -1, SQLITE_TRANSIENT) : sqlite3_bind_null(st, at);
            break;
        }
        case 'i': rc = sqlite3_bind_int64(st, at, va_arg(ap, int64_t)); break;
        case 'd': rc = sqlite3_bind_double(st, at, va_arg(ap, double)); break;
        case 'n': rc = sqlite3_bind_null(st, at); break;
        case 'b': {
            const void *p = va_arg(ap, const void *);
            size_t n = va_arg(ap, size_t);
            rc = sqlite3_bind_blob64(st, at, p ? p : "", n, SQLITE_TRANSIENT);
            break;
        }
        case 't': {
            const char *s = va_arg(ap, const char *);
            rc = bind_text(st, at, s, va_arg(ap, size_t));
            break;
        }
        case 'v': {
            const ck_sql_value *v = va_arg(ap, const ck_sql_value *);
            switch (v->kind) {
            case 's': rc = v->p ? sqlite3_bind_text(st, at, v->p, -1, SQLITE_TRANSIENT) : sqlite3_bind_null(st, at); break;
            case 't': rc = bind_text(st, at, v->p, v->len); break;
            case 'i': rc = sqlite3_bind_int64(st, at, v->i); break;
            case 'd': rc = sqlite3_bind_double(st, at, v->d); break;
            case 'n': rc = sqlite3_bind_null(st, at); break;
            case 'b': rc = sqlite3_bind_blob64(st, at, v->p ? v->p : "", v->len, SQLITE_TRANSIENT); break;
            default: return ck_fail("Can't run on %s: value %d has no kind (s, i, d, b, n, t)", ck_name(db->path), at);
            }
            break;
        }
        default: return ck_fail("Can't run on %s: '%c' is no kind of value (s, i, d, b, n, t, v)", ck_name(db->path), *t);
        }
    }
    return rc == SQLITE_OK || fail(db, "run on", sql);
}
static bool vask(ck_sql_q *q, ck_sql *db, const char *sql, const char *types, va_list ap) {
    *q = (ck_sql_q){.db = db};
    q->st = take(db, sql, &q->kept);
    q->ok = q->st && bind(db, q->st, sql, types, ap);
    return q->ok;
}
bool ck_sql_ask(ck_sql_q *q, ck_sql *db, const char *sql, const char *types, ...) {
    va_list ap;
    va_start(ap, types);
    bool ok = vask(q, db, sql, types, ap);
    va_end(ap);
    return ok;
}
bool ck_sql_next(ck_sql_q *q) {
    if (!q->ok) return false;
    int rc = sqlite3_step(q->st);
    if (rc == SQLITE_ROW) return true;
    if (rc != SQLITE_DONE) q->ok = fail(q->db, "run on", sqlite3_sql(q->st));
    return false;
}
bool ck_sql_end(ck_sql_q *q) {
    give(q->db, q->st, q->kept);
    q->st = NULL;
    return q->ok;
}
bool ck_sql_null(ck_sql_q *q, int col) { return sqlite3_column_type(q->st, col) == SQLITE_NULL; }
const char *ck_sql_text(ck_sql_q *q, int col) {
    const char *s = (const char *)sqlite3_column_text(q->st, col);
    return s ? s : "";
}
const char *ck_sql_text_len(ck_sql_q *q, int col, size_t *len) {
    const char *s = ck_sql_text(q, col); /* asked for as text first: that decides what the count is of */
    *len = (size_t)sqlite3_column_bytes(q->st, col);
    return s;
}
char *ck_sql_text_copy(ck_sql_q *q, int col) {
    const char *s = (const char *)sqlite3_column_text(q->st, col);
    return s ? ck_strdup(s) : NULL;
}
int64_t ck_sql_int(ck_sql_q *q, int col) { return sqlite3_column_int64(q->st, col); }
double ck_sql_double(ck_sql_q *q, int col) { return sqlite3_column_double(q->st, col); }
const void *ck_sql_bytes(ck_sql_q *q, int col, size_t *len) {
    const void *p = sqlite3_column_blob(q->st, col);
    if (len) *len = (size_t)sqlite3_column_bytes(q->st, col);
    return p;
}

bool ck_sql_run(ck_sql *db, const char *sql, const char *types, ...) {
    ck_sql_q q;
    va_list ap;
    va_start(ap, types);
    vask(&q, db, sql, types, ap);
    va_end(ap);
    while (ck_sql_next(&q)) {}
    return ck_sql_end(&q);
}
bool ck_sql_script(ck_sql *db, const char *sql) { return sqlite3_exec(db->c, sql, NULL, NULL, NULL) == SQLITE_OK || fail(db, "run on", sql); }
int64_t ck_sql_new_id(ck_sql *db) { return sqlite3_last_insert_rowid(db->c); }
int64_t ck_sql_changed(ck_sql *db) { return sqlite3_changes64(db->c); }

bool ck_sql_one_int(ck_sql *db, int64_t *out, const char *sql, const char *types, ...) {
    ck_sql_q q;
    va_list ap;
    va_start(ap, types);
    vask(&q, db, sql, types, ap);
    va_end(ap);
    bool there = ck_sql_next(&q) && !ck_sql_null(&q, 0);
    if (there) *out = ck_sql_int(&q, 0);
    else if (q.ok) ck_fail("%s", ""); /* "nothing there" is told apart from "went wrong" by an empty ck_error */
    return ck_sql_end(&q) && there;
}
bool ck_sql_one_text(ck_sql *db, char **out, const char *sql, const char *types, ...) {
    ck_sql_q q;
    va_list ap;
    va_start(ap, types);
    vask(&q, db, sql, types, ap);
    va_end(ap);
    bool there = ck_sql_next(&q) && !ck_sql_null(&q, 0);
    if (there) *out = ck_sql_text_copy(&q, 0);
    else if (q.ok) ck_fail("%s", "");
    return ck_sql_end(&q) && there;
}

/* ---- transactions ---- */
bool ck_sql_begin(ck_sql *db) {
    char sql[48];
    /* IMMEDIATE: whoever means to write says so at once, instead of finding out halfway that another one does too */
    snprintf(sql, sizeof sql, db->depth ? "SAVEPOINT ck%d" : "BEGIN IMMEDIATE", db->depth);
    if (!ck_sql_script(db, sql)) return false;
    db->depth++;
    return true;
}
bool ck_sql_commit(ck_sql *db) {
    char sql[48];
    if (!db->depth) return ck_fail("Can't commit on %s: nothing was begun", ck_name(db->path));
    snprintf(sql, sizeof sql, db->depth > 1 ? "RELEASE ck%d" : "COMMIT", db->depth - 1);
    if (!ck_sql_script(db, sql)) return false; /* still begun: roll back, or try again */
    db->depth--;
    return true;
}
void ck_sql_rollback(ck_sql *db) {
    char sql[64], *keep = ck_strdup(ck_error()); /* this follows a failure: what the failure said stays */
    if (!db->depth) {
        free(keep);
        return;
    }
    db->depth--;
    if (db->depth) snprintf(sql, sizeof sql, "ROLLBACK TO ck%d; RELEASE ck%d", db->depth, db->depth);
    else snprintf(sql, sizeof sql, "ROLLBACK");
    sqlite3_exec(db->c, sql, NULL, NULL, NULL);
    ck_fail("%s", keep);
    free(keep);
}

/* ---- upgrades, backups, health ---- */
int ck_sql_version(ck_sql *db) {
    int64_t v = -1;
    return ck_sql_one_int(db, &v, "PRAGMA user_version", NULL) ? (int)v : -1;
}
bool ck_sql_set_version(ck_sql *db, int v) {
    char sql[48];
    snprintf(sql, sizeof sql, "PRAGMA user_version = %d", v);
    return ck_sql_script(db, sql);
}
bool ck_sql_backup(ck_sql *db, const char *to) {
    char *tmp = ck_format("%s.tmp", to);
    sqlite3 *out = NULL;
    ck_remove(tmp);
    int rc = sqlite3_open_v2(tmp, &out, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, NULL);
    sqlite3_backup *b = rc == SQLITE_OK ? sqlite3_backup_init(out, "main", db->c, "main") : NULL;
    if (b) {
        /* in pieces, so that others can use the database meanwhile; when it is busy, wait a little and go on */
        while ((rc = sqlite3_backup_step(b, 256)) == SQLITE_OK || rc == SQLITE_BUSY || rc == SQLITE_LOCKED)
            if (rc != SQLITE_OK) sqlite3_sleep(20);
        sqlite3_backup_finish(b);
        if (rc == SQLITE_DONE) rc = SQLITE_OK;
    } else if (rc == SQLITE_OK) rc = sqlite3_errcode(out);
    bool ok = rc == SQLITE_OK;
    if (!ok) ck_fail("Can't copy the database %s to %s: %s", ck_name(db->path), to, out && sqlite3_errcode(out) != SQLITE_OK ? sqlite3_errmsg(out) : sqlite3_errstr(rc));
    sqlite3_close(out);
    if (ok) ok = ck_move(tmp, to, true);
    else {
        char *why = ck_strdup(ck_error()); /* removing what is not there would say something else */
        ck_remove(tmp);
        ck_fail("%s", why);
        free(why);
    }
    free(tmp);
    return ok;
}
bool ck_sql_check(ck_sql *db) {
    ck_sql_q q;
    ck_text found = {0};
    bool fine = false;
    for (ck_sql_ask(&q, db, "PRAGMA integrity_check(20)", NULL); ck_sql_next(&q);) {
        if (!strcmp(ck_sql_text(&q, 0), "ok")) fine = true;
        else ck_addf(&found, "%s%s", found.len ? "; " : "", ck_sql_text(&q, 0));
    }
    int code = sqlite3_errcode(db->c) & 0xff;
    if (!ck_sql_end(&q)) { /* so damaged that not even the looking got through */
        fine = false;
        if (code == SQLITE_CORRUPT || code == SQLITE_NOTADB) ck_fail("The database %s is damaged: %s", ck_name(db->path), sqlite3_errstr(code));
    } else if (!fine) ck_fail("The database %s is damaged: %s", ck_name(db->path), found.len ? ck_cstr(&found) : "it can't be read");
    if (fine) { /* rows that point at rows that are not there */
        bool lost = false;
        for (ck_sql_ask(&q, db, "PRAGMA foreign_key_check", NULL); ck_sql_next(&q) && !lost;) {
            lost = true;
            ck_fail("The database %s is damaged: a row of %s points at a row of %s that is not there", ck_name(db->path), ck_sql_text(&q, 0), ck_sql_text(&q, 2));
        }
        fine = ck_sql_end(&q) && !lost;
    }
    ck_text_free(&found);
    return fine;
}
bool ck_sql_upgrade(ck_sql *db, const char *const *steps, int count) {
    int v = ck_sql_version(db);
    if (v < 0) return false;
    if (v > count)
        return ck_fail("The database %s was made by a newer version of this program (it is at version %d, this program knows %d)", ck_name(db->path), v, count);
    if (v == count) return true;
    if (db->depth) return ck_fail("Can't upgrade %s inside a transaction", ck_name(db->path));
    int64_t things = 0;
    ck_sql_one_int(db, &things, "SELECT count(*) FROM sqlite_master", NULL);
    if (things && strcmp(db->path, ":memory:")) { /* something to lose: a copy first, and no upgrade without it */
        char *bak = ck_format("%s.v%d.bak", db->path, v);
        bool ok = ck_sql_backup(db, bak);
        free(bak);
        if (!ok) return false;
    }
    for (; v < count; v++) {
        char set[48];
        snprintf(set, sizeof set, "PRAGMA user_version = %d", v + 1);
        /* Making and changing tables can be taken back like rows can, so a step that fails halfway leaves no trace. */
        if (!ck_sql_begin(db)) return false;
        if (!ck_sql_script(db, steps[v]) || !ck_sql_script(db, set) || !ck_sql_commit(db)) {
            char *why = ck_strdup(ck_error());
            ck_sql_rollback(db);
            ck_fail("Upgrading %s to version %d failed; it is still at version %d. %s", ck_name(db->path), v + 1, v, why);
            free(why);
            return false;
        }
    }
    return true;
}
