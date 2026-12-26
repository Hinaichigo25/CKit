/* ckcsv.c - see ckcsv.h. */
#include "ckcsv.h"

#include <stdlib.h>
#include <string.h>

typedef struct cells {
    char **v;
    size_t n, cap;
    size_t *row; /* where each line starts in v */
    size_t nrow, rowcap;
} cells;

/* One line's cells from *at on. A line with nothing on it adds no cells. False: a quote is still open at the end, and *at
   is where it opened. */
static bool line(ck_csv *t, const char **at, const char *end, char sep, cells *c, ck_text *cell) {
    const char *p = *at;
    if (p < end && (*p == '\n' || *p == '\r')) { /* empty */
        *at = p + (*p == '\r' && p + 1 < end && p[1] == '\n' ? 2 : 1);
        return true;
    }
    CK_PUSH(c->row, c->nrow, c->rowcap, c->n);
    for (bool more = true; more;) {
        ck_text_clear(cell);
        if (p < end && *p == '"') {
            for (*at = p++;; p++) {
                if (p == end) return false;
                if (*p != '"') ck_addc(cell, *p);
                else if (p + 1 < end && p[1] == '"') ck_addc(cell, *p++);
                else break;
            }
            p++;
        }
        for (; p < end && *p != sep && *p != '\n' && *p != '\r'; p++) ck_addc(cell, *p); /* also what follows a closing quote */
        CK_PUSH(c->v, c->n, c->cap, ck_arena_strndup(&t->mem, ck_cstr(cell), strlen(ck_cstr(cell))));
        more = p < end && *p == sep;
        if (more) p++;
    }
    if (p < end) p += *p == '\r' && p + 1 < end && p[1] == '\n' ? 2 : 1;
    *at = p;
    return true;
}
bool ck_csv_read(ck_csv *t, const char *text, size_t len) {
    ck_csv_free(t);
    char sep = t->sep ? t->sep : ',';
    const char *p = text, *end = text + len;
    if (len >= 3 && !memcmp(p, "\xef\xbb\xbf", 3)) p += 3;
    cells c = {0};
    ck_text cell = {0};
    bool ok = true;
    while (ok && p < end) ok = line(t, &p, end, sep, &c, &cell);
    if (!ok) {
        size_t at = 1;
        for (const char *q = text; q < p; q++) at += *q == '\n';
        ck_fail("Line %zu of the table opens a quote that is never closed", at);
    }
    for (size_t r = 0; ok && r < c.nrow; r++) {
        size_t count = (r + 1 < c.nrow ? c.row[r + 1] : c.n) - c.row[r];
        if (count > t->cols) t->cols = count;
    }
    if (ok && c.nrow) {
        static char none[] = "";
        char ***rows = ck_arena_alloc(&t->mem, c.nrow * sizeof *rows);
        for (size_t r = 0; r < c.nrow; r++) {
            size_t count = (r + 1 < c.nrow ? c.row[r + 1] : c.n) - c.row[r];
            rows[r] = ck_arena_alloc(&t->mem, t->cols * sizeof **rows);
            for (size_t k = 0; k < t->cols; k++) rows[r][k] = k < count ? c.v[c.row[r] + k] : none;
        }
        t->names = rows[0], t->rows = rows + 1, t->n = c.nrow - 1;
    }
    free(c.v), free(c.row), ck_text_free(&cell);
    if (!ok) ck_csv_free(t);
    return ok;
}
bool ck_csv_load(ck_csv *t, const char *path) {
    size_t len;
    char *text = ck_read_file(path, &len);
    if (!text) return ck_csv_free(t), false;
    bool ok = ck_csv_read(t, text, len);
    if (!ok) {
        char *why = ck_strdup(ck_error());
        ck_fail_why(why, "Can't read %s", path);
        free(why);
    }
    free(text);
    return ok;
}
void ck_csv_free(ck_csv *t) {
    ck_arena_free(&t->mem);
    *t = (ck_csv){.sep = t->sep};
}
int ck_csv_col(const ck_csv *t, const char *name) {
    for (size_t k = 0; k < t->cols; k++)
        if (!strcmp(t->names[k], name)) return (int)k;
    return -1;
}
const char *ck_csv_at(const ck_csv *t, size_t row, int col) { return row < t->n && col >= 0 && (size_t)col < t->cols ? t->rows[row][col] : ""; }

void ck_csv_cell(ck_text *out, const char *s, char sep) {
    const char special[] = {sep ? sep : ',', '"', '\r', '\n', 0};
    if (!s[strcspn(s, special)]) {
        ck_add(out, s);
        return;
    }
    ck_addc(out, '"');
    for (; *s; s++) {
        if (*s == '"') ck_addc(out, '"');
        ck_addc(out, *s);
    }
    ck_addc(out, '"');
}
void ck_csv_row(ck_text *out, const char *const *cells, size_t n, char sep) {
    if (n == 1 && !cells[0][0]) ck_add(out, "\"\""); /* or reading it back would skip the line as empty */
    else
        for (size_t i = 0; i < n; i++) {
            if (i) ck_addc(out, sep ? sep : ',');
            ck_csv_cell(out, cells[i], sep);
        }
    ck_add(out, "\r\n");
}
