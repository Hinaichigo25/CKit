/* cklinalg.h - fast products of large tables of numbers, eigenvectors, and the main directions of a cloud of points
   (PCA). Part of ckit::base. Tables are row after row without gaps: row i, column j of an m x n table is t[i * n + j].

       float *sims = ck_alloc(m * n * sizeof *sims);
       ck_mat_mul_t(a, m, k, b, n, sims);                sims[i * n + j] is row i of a with row j of b

       ck_pca p;
       ck_pca_fit(&p, rows, n, 1024, 50, NULL);          the 50 directions in which the rows differ most
       float *small = ck_pca_apply(&p, rows, n);         the same rows with 50 numbers each instead of 1024
       free(small), ck_pca_free(&p);

   ck_vec_scores (ckvec.h) gives the same table as ck_mat_mul_t, and gives it to the last bit on every processor. The
   products here are about twice as fast for rows of 1024 numbers, but their last digits depend on the processor: with
   AVX2 and FMA (nearly every PC since 2013) a product and its sum are rounded once, without them twice. How many
   threads work on it never changes a digit. */
#ifndef CKIT_CKLINALG_H
#define CKIT_CKLINALG_H

#include "base.h"

/* ---- products of whole tables, over all cores ---- */

/* c (m x n) += a (m x k) times b (k x n). */
void ck_mat_add(const float *a, const float *b, float *c, size_t m, size_t k, size_t n);
/* out (m x n) = the rows of a (m x k) against the rows of b (n x k). */
void ck_mat_mul_t(const float *a, size_t m, size_t k, const float *b, size_t n, float *out);
bool ck_mat_fast(void); /* AVX2 and FMA are there */

/* ---- The same in tiles, for a table of rows against rows that is too large to keep (every one of 100,000 against every
   other): the rows are laid out once for the processor, then each thread asks for one tile at a time and keeps what it
   needs of it. A sum goes along the row in stretches as numpy's (OpenBLAS's) does on such a processor, so most of the
   results are numpy's to the last bit.

       ck_panels p;
       ck_panels_make(&p, rows, dim, NULL, n, dim);
       in a ck_parallel:  ck_panels_dot(&p, i, 192, &p, j, 192, tile, 192);     ---- */

typedef struct {
    float *data; /* 16 rows together: their first values, then their second ones. Rows past the last are zeros */
    void *mem;
    size_t rows, k;
} ck_panels;
/* Copies `rows` rows: number pick[0], pick[1] ... of m, or the first ones if pick is NULL. A row begins every `stride`
   values, and its first k count. */
void ck_panels_make(ck_panels *p, const float *m, size_t stride, const int *pick, size_t rows, size_t k);
void ck_panels_free(ck_panels *p);
/* c[i * ldc + j] = row i0 + i of a with row j0 + j of b, for i < ni and j < nj. j0 must be a multiple of 16, and k the same
   in both. Runs on the thread that calls it. */
void ck_panels_dot(const ck_panels *a, size_t i0, size_t ni, const ck_panels *b, size_t j0, size_t nj, float *c, size_t ldc);

/* ---- eigenvectors of symmetric tables: values ascending into values (n), the vectors, of length 1, as rows into
   vectors (n x n). The work grows with n * n * n: 500 take a moment, 5,000 many minutes. ---- */

void ck_eigen(const double *a, size_t n, double *values, double *vectors);
/* For one that has only its diagonal (n) and the n - 1 values beside it. */
void ck_eigen_tridiag(const double *diag, const double *off, size_t n, double *values, double *vectors);
/* Only the k largest, largest first, for one whose eigenvalues are 0 or more (a covariance): vectors is k x n. Exact up
   to n = 200; above that it closes in on them from random vectors in `iters` steps (40 is plenty). seed picks those,
   and the same seed gives the same digits. */
void ck_eigen_top(const double *a, size_t n, size_t k, int iters, uint64_t seed, double *values, double *vectors);

/* ---- the main directions ---- */

/* The sum over the rows of (row - mean) times itself, dim x dim (caller frees). pick: as for ck_panels_make. Divided by
   rows - 1 it is the covariance. */
double *ck_covariance(const float *x, size_t dim, const int *pick, size_t rows, const double *mean);

typedef struct {
    size_t k, dim;
    double *mean, *components, *variances; /* dim; k x dim, each of length 1; k, how much the rows differ along each */
} ck_pca;
typedef struct {
    uint64_t seed;           /* 0 for 42. The same rows and seed give the same digits */
    bool (*stop)(void *ctx); /* NULL, or asked now and then: true ends it */
    void *stop_ctx;
} ck_pca_how;
/* The k directions (at most n or dim) in which the n rows of x differ most, first the one with the most. The largest number
   of each is positive, as scikit-learn has it. False only when it was stopped; p then holds nothing. how may be NULL. */
bool ck_pca_fit(ck_pca *p, const float *x, size_t n, size_t dim, size_t k, const ck_pca_how *how);
float *ck_pca_apply(const ck_pca *p, const float *x, size_t n); /* n x k; caller frees */
void ck_pca_free(ck_pca *p);

#endif
