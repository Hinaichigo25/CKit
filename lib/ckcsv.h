/* ckcsv.h - tables as text with commas between the cells, as Excel and Python's csv module read and write them
   (RFC 4180). Part of ckit::base.

       ck_csv t = {0};                                   or {.sep = ';'} for another sign between the cells
       if (!ck_csv_load(&t, "prices.csv")) return false;
       int price = ck_csv_col(&t, "Price");              -1 if the first line has no such name
       for (size_t i = 0; i < t.n; i++) use(ck_csv_at(&t, i, price));
       ck_csv_free(&t);

   Reading takes a UTF-8 mark at the start, lines that end in \n, \r\n or \r, cells in quotes with commas, line ends
   and "" for a quote inside, and skips empty lines. Every row gets as many cells as the longest line has, the missing
   ones "". Only a quote that is never closed is refused. */
#ifndef CKIT_CKCSV_H
#define CKIT_CKCSV_H

#include "base.h"

typedef struct ck_csv {
    char sep;      /* what stands between two cells; 0 means a comma */
    char **names;  /* the first line: names[0 .. cols) */
    char ***rows;  /* the lines after it: rows[i][0 .. cols) */
    size_t n, cols;
    ck_arena mem;
} ck_csv;

bool ck_csv_read(ck_csv *t, const char *text, size_t len); /* what was in t before is freed */
bool ck_csv_load(ck_csv *t, const char *path);
void ck_csv_free(ck_csv *t);                               /* t is empty again and keeps its sep */
int ck_csv_col(const ck_csv *t, const char *name);         /* which column has this name, exactly; -1 for none */
const char *ck_csv_at(const ck_csv *t, size_t row, int col); /* the cell; "" if there is no such row or column */

/* Writing, into a growing text:

       ck_text out = {0};
       ck_csv_row(&out, (const char *[]){"Name", "Price"}, 2, 0);
       ck_csv_row(&out, (const char *[]){name, price}, 2, 0);
       ck_replace_file(path, out.p, out.len);

   A cell is put in quotes only when it has to be, and a row ends in \r\n, as csv.writer and Excel do. */
void ck_csv_cell(ck_text *out, const char *s, char sep); /* one cell, without what stands before or after it */
void ck_csv_row(ck_text *out, const char *const *cells, size_t n, char sep);

#endif
