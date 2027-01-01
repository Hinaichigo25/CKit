/* cklinalg.c - see cklinalg.h. */
#include "cklinalg.h"

#include <float.h>
#include <stdlib.h>
#include <string.h>

#include "base.h"
#include "ckmath.h"
#include "ckparallel.h"
#include "ckvec.h"
#ifdef CK_X86_SIMD
#include <immintrin.h>
#endif

static size_t least(size_t a, size_t b) { return a < b ? a : b; }

/* For the tests: as on a processor without AVX2 and FMA. */
void ck_mat_plain_(bool on);
static bool plain_only;
void ck_mat_plain_(bool on) { plain_only = on; }
bool ck_mat_fast(void) {
#ifdef CK_X86_SIMD
    return !plain_only && __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma");
#else
    return false;
#endif
}

/* ---------------------------------------------------------------- products

   No arrays of __m256 anywhere here: gcc on Windows can't align them on the stack (GCC bug 54412, PITFALLS.md). */

typedef struct {
    const float *a, *b;
    float *c;
    size_t k, n;
    bool simd;
} mul_ctx32;

/* Columns [from, n) of rows [lo, hi), for CPUs without AVX2 and the last n % 16 columns. */
static void add_plain(const mul_ctx32 *g, size_t lo, size_t hi, size_t from) {
    for (size_t i = lo; i < hi; i++) {
        float *c = g->c + i * g->n;
        for (size_t p = 0; p < g->k; p++) {
            float v = g->a[i * g->k + p];
            const float *b = g->b + p * g->n;
            for (size_t j = from; j < g->n; j++) c[j] += v * b[j];
        }
    }
}

/* Blocks of the inner dimension and of c's columns, so the piece of b in use (KC x NC floats, 256 KB) stays in L2
   while a thread's rows go by: without them, a long inner dimension reads all of b from memory for every 4 rows. */
enum { KC = 256, NC = 256 };

#ifdef CK_X86_SIMD
/* c[i..i+4, j0..j1) += a[i..i+4, p0..p1) . b[p0..p1, j0..j1), 16 columns at a time: b is read once for the four. */
__attribute__((target("avx2,fma"))) static void add_rows4(const mul_ctx32 *g, size_t i, size_t j0, size_t j1,
                                                          size_t p0, size_t p1) {
    size_t k = g->k, n = g->n;
    const float *a = g->a + i * k;
    for (size_t j = j0; j < j1; j += 16) {
        __m256 c0 = _mm256_setzero_ps(), c1 = c0, c2 = c0, c3 = c0, c4 = c0, c5 = c0, c6 = c0, c7 = c0;
        for (size_t p = p0; p < p1; p++) {
            __m256 b0 = _mm256_loadu_ps(g->b + p * n + j), b1 = _mm256_loadu_ps(g->b + p * n + j + 8);
            __m256 v = _mm256_broadcast_ss(a + p);
            c0 = _mm256_fmadd_ps(v, b0, c0);
            c1 = _mm256_fmadd_ps(v, b1, c1);
            v = _mm256_broadcast_ss(a + k + p);
            c2 = _mm256_fmadd_ps(v, b0, c2);
            c3 = _mm256_fmadd_ps(v, b1, c3);
            v = _mm256_broadcast_ss(a + 2 * k + p);
            c4 = _mm256_fmadd_ps(v, b0, c4);
            c5 = _mm256_fmadd_ps(v, b1, c5);
            v = _mm256_broadcast_ss(a + 3 * k + p);
            c6 = _mm256_fmadd_ps(v, b0, c6);
            c7 = _mm256_fmadd_ps(v, b1, c7);
        }
        float *c = g->c + i * n + j;
        _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), c0));
        _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), c1));
        c += n;
        _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), c2));
        _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), c3));
        c += n;
        _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), c4));
        _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), c5));
        c += n;
        _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), c6));
        _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), c7));
    }
}

__attribute__((target("avx2,fma"))) static void add_row1(const mul_ctx32 *g, size_t i, size_t j0, size_t j1,
                                                         size_t p0, size_t p1) {
    const float *a = g->a + i * g->k;
    for (size_t j = j0; j < j1; j += 16) {
        __m256 c0 = _mm256_setzero_ps(), c1 = c0;
        for (size_t p = p0; p < p1; p++) {
            __m256 v = _mm256_broadcast_ss(a + p);
            c0 = _mm256_fmadd_ps(v, _mm256_loadu_ps(g->b + p * g->n + j), c0);
            c1 = _mm256_fmadd_ps(v, _mm256_loadu_ps(g->b + p * g->n + j + 8), c1);
        }
        float *c = g->c + i * g->n + j;
        _mm256_storeu_ps(c, _mm256_add_ps(_mm256_loadu_ps(c), c0));
        _mm256_storeu_ps(c + 8, _mm256_add_ps(_mm256_loadu_ps(c + 8), c1));
    }
}
#endif

/* Each element of c gets its KC-long partial sums in order of p, whoever does its rows. */
static void add_work(void *ctx, size_t lo, size_t hi) {
    const mul_ctx32 *g = ctx;
#ifdef CK_X86_SIMD
    size_t end = g->simd ? g->n & ~(size_t)15 : 0;
    for (size_t p0 = 0; p0 < g->k && end; p0 += KC) {
        size_t p1 = least(p0 + KC, g->k);
        for (size_t j0 = 0; j0 < end; j0 += NC) {
            size_t j1 = least(j0 + NC, end), i = lo;
            for (; i + 4 <= hi; i += 4) add_rows4(g, i, j0, j1, p0, p1);
            for (; i < hi; i++) add_row1(g, i, j0, j1, p0, p1);
        }
    }
    if (end < g->n) add_plain(g, lo, hi, end);
#else
    add_plain(g, lo, hi, 0);
#endif
}

void ck_mat_add(const float *a, const float *b, float *c, size_t m, size_t k, size_t n) {
    if (!m || !k || !n) return;
    mul_ctx32 g = {a, b, c, k, n, ck_mat_fast()};
    if (m * k * n < 4000000) add_work(&g, 0, m);
    else ck_parallel(m, 32, add_work, &g); /* pieces of 32 rows: a multiple of 4, so the split changes nothing */
}

/* Padded so no column falls to the scalar loop (k-means has 60). */
void ck_mat_mul_t(const float *a, size_t m, size_t k, const float *b, size_t n, float *out) {
    if (!m || !n) return;
    size_t n16 = (n + 15) & ~(size_t)15;
    float *bt = ck_calloc(k * n16 + 1, sizeof *bt), *c = n16 == n ? out : ck_alloc(m * n16 * sizeof *c);
    for (size_t j = 0; j < n; j++)
        for (size_t p = 0; p < k; p++) bt[p * n16 + j] = b[j * k + p];
    memset(c, 0, m * n16 * sizeof *c);
    ck_mat_add(a, bt, c, m, k, n16);
    if (c != out) {
        for (size_t i = 0; i < m; i++) memcpy(out + i * n, c + i * n16, n * sizeof *out);
        free(c);
    }
    free(bt);
}

/* ---- A . B^T in numpy's order ---- */

enum { NP_Q = 320, PW = 16, MR = 6 }; /* OpenBLAS's GEMM_Q for its Haswell sgemm; panel width; rows of a tile */

static size_t stretch(size_t k, size_t done) {
    size_t left = k - done;
    if (left >= 2 * NP_Q) return NP_Q;
    return left > NP_Q ? (left + 1) / 2 : left;
}

typedef struct {
    ck_panels *p;
    const float *m;
    size_t ld;
    const int *idx;
} pack_ctx;

static void pack_some(void *ctx, size_t from, size_t to) {
    const pack_ctx *c = ctx;
    size_t k = c->p->k;
    for (size_t g = from; g < to; g++) {
        float *dst = c->p->data + g * k * PW;
        for (size_t r = 0; r < PW; r++) {
            size_t i = g * PW + r;
            if (i >= c->p->rows) {
                for (size_t q = 0; q < k; q++) dst[q * PW + r] = 0;
                continue;
            }
            const float *src = c->m + (c->idx ? (size_t)c->idx[i] : i) * c->ld;
            for (size_t q = 0; q < k; q++) dst[q * PW + r] = src[q];
        }
    }
}

void ck_panels_make(ck_panels *p, const float *m, size_t ld, const int *idx, size_t rows, size_t k) {
    size_t groups = (rows + PW - 1) / PW;
    p->mem = ck_alloc(groups * k * PW * sizeof(float) + 64);
    p->data = (float *)(((uintptr_t)p->mem + 63) & ~(uintptr_t)63);
    p->rows = rows, p->k = k;
    ck_parallel(groups, 0, pack_some, &(pack_ctx){p, m, ld, idx});
}

void ck_panels_free(ck_panels *p) {
    free(p->mem);
    *p = (ck_panels){0};
}

/* c[r * ldc + j] (+)= the sum over p < kb of a[r][p * 16] * b[p * 16 + j], for r < 6 and j < 16: one stretch of
   numpy's sum, which the first stretch stores and the others add. */
typedef void tile_fn(const float *const a[MR], const float *b, size_t kb, float *c, size_t ldc, bool first);

/* 12 sums of 8 in registers: per step, two loads of b, six broadcasts of a, twelve FMAs. */
#ifdef CK_X86_SIMD
__attribute__((target("avx2,fma"))) static void tile_fma(const float *const a[MR], const float *b, size_t kb, float *c,
                                                        size_t ldc, bool first) {
    const float *a0 = a[0], *a1 = a[1], *a2 = a[2], *a3 = a[3], *a4 = a[4], *a5 = a[5];
    __m256 c00 = _mm256_setzero_ps(), c01 = c00, c10 = c00, c11 = c00, c20 = c00, c21 = c00, c30 = c00, c31 = c00,
           c40 = c00, c41 = c00, c50 = c00, c51 = c00;
    for (size_t o = 0; o < kb * PW; o += PW) {
        __m256 b0 = _mm256_load_ps(b + o), b1 = _mm256_load_ps(b + o + 8), v = _mm256_broadcast_ss(a0 + o);
        c00 = _mm256_fmadd_ps(v, b0, c00), c01 = _mm256_fmadd_ps(v, b1, c01);
        v = _mm256_broadcast_ss(a1 + o);
        c10 = _mm256_fmadd_ps(v, b0, c10), c11 = _mm256_fmadd_ps(v, b1, c11);
        v = _mm256_broadcast_ss(a2 + o);
        c20 = _mm256_fmadd_ps(v, b0, c20), c21 = _mm256_fmadd_ps(v, b1, c21);
        v = _mm256_broadcast_ss(a3 + o);
        c30 = _mm256_fmadd_ps(v, b0, c30), c31 = _mm256_fmadd_ps(v, b1, c31);
        v = _mm256_broadcast_ss(a4 + o);
        c40 = _mm256_fmadd_ps(v, b0, c40), c41 = _mm256_fmadd_ps(v, b1, c41);
        v = _mm256_broadcast_ss(a5 + o);
        c50 = _mm256_fmadd_ps(v, b0, c50), c51 = _mm256_fmadd_ps(v, b1, c51);
    }
#define PUT(r, lo, hi)                                                                              \
    do {                                                                                            \
        float *row = c + (size_t)(r) * ldc;                                                         \
        _mm256_storeu_ps(row, first ? (lo) : _mm256_add_ps(_mm256_loadu_ps(row), (lo)));            \
        _mm256_storeu_ps(row + 8, first ? (hi) : _mm256_add_ps(_mm256_loadu_ps(row + 8), (hi)));    \
    } while (0)
    PUT(0, c00, c01);
    PUT(1, c10, c11);
    PUT(2, c20, c21);
    PUT(3, c30, c31);
    PUT(4, c40, c41);
    PUT(5, c50, c51);
#undef PUT
}

/* Without AVX2 + FMA: SSE, which every x86-64 CPU has, 6 x 8 at a time (12 sums of 4 in registers); each product is
   rounded, then added. */
static void tile_plain(const float *const a[MR], const float *b, size_t kb, float *c, size_t ldc, bool first) {
    for (int h = 0; h < PW; h += 8) {
        __m128 s[MR][2];
#pragma GCC unroll 6
        for (int r = 0; r < MR; r++) s[r][0] = s[r][1] = _mm_setzero_ps();
        for (size_t o = 0; o < kb * PW; o += PW) {
            __m128 b0 = _mm_load_ps(b + o + h), b1 = _mm_load_ps(b + o + h + 4);
#pragma GCC unroll 6
            for (int r = 0; r < MR; r++) {
                __m128 v = _mm_set1_ps(a[r][o]);
                s[r][0] = _mm_add_ps(s[r][0], _mm_mul_ps(v, b0));
                s[r][1] = _mm_add_ps(s[r][1], _mm_mul_ps(v, b1));
            }
        }
        for (int r = 0; r < MR; r++)
            for (int q = 0; q < 2; q++) {
                float *x = c + (size_t)r * ldc + h + 4 * q;
                _mm_storeu_ps(x, first ? s[r][q] : _mm_add_ps(_mm_loadu_ps(x), s[r][q]));
            }
    }
}
#else
static void tile_plain(const float *const a[MR], const float *b, size_t kb, float *c, size_t ldc, bool first) {
    float s[MR][PW];
    memset(s, 0, sizeof s);
    for (size_t o = 0; o < kb * PW; o += PW)
        for (int r = 0; r < MR; r++) {
            float v = a[r][o];
            for (int j = 0; j < PW; j++) s[r][j] += v * b[o + (size_t)j];
        }
    for (int r = 0; r < MR; r++) {
        float *row = c + (size_t)r * ldc;
        if (first) memcpy(row, s[r], PW * sizeof *row);
        else
            for (int j = 0; j < PW; j++) row[j] += s[r][j];
    }
}
#endif

/* Stretch by stretch (as numpy adds them); within one, panel by panel of b (its 16 x kb values stay in L1) against
   every 6 rows of a (whose ni x kb values stay in L2). A tile past the edges goes through `edge`. */
void ck_panels_dot(const ck_panels *a, size_t i0, size_t ni, const ck_panels *b, size_t j0, size_t nj, float *c,
                     size_t ldc) {
    size_t k = a->k;
    if (!ni || !nj) return;
    if (!k) {
        for (size_t i = 0; i < ni; i++) memset(c + i * ldc, 0, nj * sizeof *c);
        return;
    }
#ifdef CK_X86_SIMD
    tile_fn *tile = ck_mat_fast() ? tile_fma : tile_plain;
#else
    tile_fn *tile = tile_plain;
#endif
    float edge[MR * PW] = {0};
    size_t g0 = j0 / PW, g1 = (j0 + nj + PW - 1) / PW;
    for (size_t p0 = 0, kb; p0 < k; p0 += kb) {
        kb = stretch(k, p0);
        bool first = p0 == 0;
        for (size_t g = g0; g < g1; g++) {
            const float *bp = b->data + (g * k + p0) * PW;
            size_t jc = g * PW - j0, cols = least(PW, nj - jc);
            for (size_t ir = 0; ir < ni; ir += MR) {
                size_t rows = least(MR, ni - ir);
                const float *ap[MR];
                for (size_t r = 0; r < MR; r++) { /* a short tile repeats its last row */
                    size_t i = i0 + ir + (r < rows ? r : rows - 1);
                    ap[r] = a->data + ((i / PW) * k + p0) * PW + i % PW;
                }
                float *cp = c + ir * ldc + jc;
                if (rows == MR && cols == PW) {
                    tile(ap, bp, kb, cp, ldc, first);
                    continue;
                }
                for (size_t r = 0; r < rows && !first; r++) memcpy(edge + r * PW, cp + r * ldc, cols * sizeof *c);
                tile(ap, bp, kb, edge, PW, first);
                for (size_t r = 0; r < rows; r++) memcpy(cp + r * ldc, edge + r * PW, cols * sizeof *c);
            }
        }
    }
}

/* ---------------------------------------------------------------- eigenvectors */

/* Implicit QL on a tridiagonal matrix (diagonal d, off-diagonal e with e[i] joining i and i + 1, e[n-1] = 0),
   rotating the rows of W along. ck_hypot keeps the result the same on every thread. */
static void tql2(double *d, double *e, double *W, ptrdiff_t n) {
    double f = 0, tst1 = 0, eps = DBL_EPSILON;
    for (ptrdiff_t l = 0; l < n; l++) {
        tst1 = ck_fmax(tst1, ck_fabs(d[l]) + ck_fabs(e[l]));
        ptrdiff_t m = l;
        while (m < n && ck_fabs(e[m]) > eps * tst1) m++;
        if (m == n) m = n - 1;
        for (int iter = 1; m > l; iter++) {
            double g = d[l], p = (d[l + 1] - g) / (2 * e[l]), r = ck_hypot(p, 1);
            if (p < 0) r = -r;
            d[l] = e[l] / (p + r);
            d[l + 1] = e[l] * (p + r);
            double dl1 = d[l + 1], h = g - d[l];
            for (ptrdiff_t i = l + 2; i < n; i++) d[i] -= h;
            f += h;
            p = d[m];
            double c = 1, c2 = 1, c3 = 1, el1 = e[l + 1], s = 0, s2 = 0;
            for (ptrdiff_t i = m - 1; i >= l; i--) {
                c3 = c2;
                c2 = c;
                s2 = s;
                g = c * e[i];
                h = c * p;
                r = ck_hypot(p, e[i]);
                e[i + 1] = s * r;
                s = e[i] / r;
                c = p / r;
                p = c * d[i] - s * g;
                d[i + 1] = h + s * (c * g + s * d[i]);
                double *w0 = W + i * n, *w1 = w0 + n; /* on the transpose, so each rotation touches two whole rows */
                for (ptrdiff_t k = 0; k < n; k++) {
                    double hk = w1[k];
                    w1[k] = s * w0[k] + c * hk;
                    w0[k] = c * w0[k] - s * hk;
                }
            }
            p = -s * s2 * c3 * el1 * e[l] / dl1;
            e[l] = s * p;
            d[l] = c * p;
            if (!(ck_fabs(e[l]) > eps * tst1) || iter > 100) break;
        }
        d[l] += f;
        e[l] = 0;
    }
}

/* Eigenvalues ascending, with their rows of W, into values and vectors (selection sort, as JAMA's). */
static void eig_out(const double *d, const double *W, size_t count, double *values, double *vectors) {
    size_t *order = ck_alloc((count + 1) * sizeof *order);
    for (size_t i = 0; i < count; i++) order[i] = i;
    for (size_t i = 0; i < count; i++) {
        size_t k = i;
        for (size_t j = i + 1; j < count; j++)
            if (d[order[j]] < d[order[k]]) k = j;
        size_t t = order[i];
        order[i] = order[k];
        order[k] = t;
        values[i] = d[order[i]];
        memcpy(vectors + i * count, W + order[i] * count, count * sizeof *W);
    }
    free(order);
}

/* Householder reduction to tridiagonal form, then implicit QL (after JAMA). */
void ck_eigen(const double *a, size_t count, double *values, double *vectors) {
    ptrdiff_t n = (ptrdiff_t)count;
    if (!n) return;
    double *V = ck_alloc(count * count * sizeof *V), *d = ck_calloc(count, sizeof *d), *e = ck_calloc(count, sizeof *e);
    memcpy(V, a, count * count * sizeof *V);
#define v(i, j) V[(i) * n + (j)]
    for (ptrdiff_t j = 0; j < n; j++) d[j] = v(n - 1, j);
    for (ptrdiff_t i = n - 1; i > 0; i--) {
        double scale = 0, h = 0;
        for (ptrdiff_t k = 0; k < i; k++) scale += ck_fabs(d[k]);
        if (scale == 0) {
            e[i] = d[i - 1];
            for (ptrdiff_t j = 0; j < i; j++) {
                d[j] = v(i - 1, j);
                v(i, j) = v(j, i) = 0;
            }
        } else {
            for (ptrdiff_t k = 0; k < i; k++) {
                d[k] /= scale;
                h += d[k] * d[k];
            }
            double f = d[i - 1], g = f > 0 ? -ck_sqrt(h) : ck_sqrt(h);
            e[i] = scale * g;
            h -= f * g;
            d[i - 1] = f - g;
            for (ptrdiff_t j = 0; j < i; j++) e[j] = 0;
            for (ptrdiff_t j = 0; j < i; j++) {
                f = d[j];
                v(j, i) = f;
                g = e[j] + v(j, j) * f;
                for (ptrdiff_t k = j + 1; k < i; k++) {
                    g += v(k, j) * d[k];
                    e[k] += v(k, j) * f;
                }
                e[j] = g;
            }
            f = 0;
            for (ptrdiff_t j = 0; j < i; j++) {
                e[j] /= h;
                f += e[j] * d[j];
            }
            double hh = f / (h + h);
            for (ptrdiff_t j = 0; j < i; j++) e[j] -= hh * d[j];
            for (ptrdiff_t j = 0; j < i; j++) {
                f = d[j];
                g = e[j];
                for (ptrdiff_t k = j; k < i; k++) v(k, j) -= f * e[k] + g * d[k];
                d[j] = v(i - 1, j);
                v(i, j) = 0;
            }
        }
        d[i] = h;
    }
    for (ptrdiff_t i = 0; i < n - 1; i++) {
        v(n - 1, i) = v(i, i);
        v(i, i) = 1;
        double h = d[i + 1];
        if (h != 0) {
            for (ptrdiff_t k = 0; k <= i; k++) d[k] = v(k, i + 1) / h;
            for (ptrdiff_t j = 0; j <= i; j++) {
                double g = 0;
                for (ptrdiff_t k = 0; k <= i; k++) g += v(k, i + 1) * v(k, j);
                for (ptrdiff_t k = 0; k <= i; k++) v(k, j) -= g * d[k];
            }
        }
        for (ptrdiff_t k = 0; k <= i; k++) v(k, i + 1) = 0;
    }
    for (ptrdiff_t j = 0; j < n; j++) {
        d[j] = v(n - 1, j);
        v(n - 1, j) = 0;
    }
    v(n - 1, n - 1) = 1;
    e[0] = 0;
    double *W = ck_alloc(count * count * sizeof *W);
    for (ptrdiff_t i = 0; i < n; i++)
        for (ptrdiff_t j = 0; j < n; j++) W[j * n + i] = v(i, j);
#undef v
    free(V);
    for (ptrdiff_t i = 1; i < n; i++) e[i - 1] = e[i];
    e[n - 1] = 0;
    tql2(d, e, W, n);
    eig_out(d, W, count, values, vectors);
    free(W);
    free(d);
    free(e);
}

void ck_eigen_tridiag(const double *diag, const double *off, size_t count, double *values, double *vectors) {
    if (!count) return;
    double *d = ck_alloc(count * sizeof *d), *e = ck_calloc(count, sizeof *e);
    double *W = ck_calloc(count * count, sizeof *W);
    memcpy(d, diag, count * sizeof *d);
    if (count > 1) memcpy(e, off, (count - 1) * sizeof *e);
    for (size_t i = 0; i < count; i++) W[i * count + i] = 1;
    tql2(d, e, W, (ptrdiff_t)count);
    eig_out(d, W, count, values, vectors);
    free(W);
    free(d);
    free(e);
}

/* ---------------------------------------------------------------- covariance */

enum { COV_BLOCK = 512, COV_TILE = 32 };

typedef struct {
    const float *x;
    const int *rows;
    const double *mean;
    float *t;    /* d x b: the centred block, transposed (row j is column j over the block's rows) */
    double *cov; /* d x d, upper triangle */
    size_t d, b, s;
} cov_ctx;

static void cov_fill(void *arg, size_t from, size_t to) { /* columns [from, to) of the block */
    const cov_ctx *c = arg;
    for (size_t i = 0; i < c->b; i++) {
        size_t r = c->rows ? (size_t)c->rows[c->s + i] : c->s + i;
        const float *xr = c->x + r * c->d;
        for (size_t j = from; j < to; j++) c->t[j * c->b + i] = (float)((double)xr[j] - c->mean[j]);
    }
}

/* Tiles of 32 x 32 entries, so both strips of the block stay in the core's cache. Row tile tj costs d - 32 tj. */
static void cov_tiles(void *arg, size_t from, size_t to) {
    const cov_ctx *c = arg;
    for (size_t tj = from; tj < to; tj++) {
        size_t j0 = tj * COV_TILE, j1 = least(j0 + COV_TILE, c->d);
        for (size_t k0 = j0; k0 < c->d; k0 += COV_TILE) {
            size_t k1 = least(k0 + COV_TILE, c->d);
            for (size_t j = j0; j < j1; j++) {
                const float *a = c->t + j * c->b;
                double *out = c->cov + j * c->d;
                for (size_t k = k0 > j ? k0 : j; k < k1; k++) out[k] += (double)ck_dotf(a, c->t + k * c->b, c->b);
            }
        }
    }
}

typedef struct {
    bool (*fn)(void *ctx);
    void *ctx;
} stopper;

static bool stopped(const stopper *s) { return s && s->fn && s->fn(s->ctx); }

/* ck_covariance, asking s between blocks: NULL once it says stop. */
static double *covariance(const float *x, size_t dim, const int *rows, size_t n_rows, const double *mean,
                          const stopper *s) {
    size_t d = dim;
    double *cov = ck_calloc(d * d + 1, sizeof *cov);
    if (!d) return cov;
    cov_ctx c = {.x = x, .rows = rows, .mean = mean, .t = ck_alloc(d * COV_BLOCK * sizeof(float)), .cov = cov, .d = d};
    size_t tiles = (d + COV_TILE - 1) / COV_TILE;
    for (c.s = 0; c.s < n_rows; c.s += c.b) {
        if (stopped(s)) {
            free(c.t), free(cov);
            return NULL;
        }
        c.b = least(COV_BLOCK, n_rows - c.s);
        ck_parallel(d, 64, cov_fill, &c);
        ck_parallel(tiles, 1, cov_tiles, &c);
    }
    for (size_t j = 0; j < d; j++)
        for (size_t k = j + 1; k < d; k++) cov[k * d + j] = cov[j * d + k];
    free(c.t);
    return cov;
}

double *ck_covariance(const float *x, size_t dim, const int *rows, size_t n_rows, const double *mean) {
    return covariance(x, dim, rows, n_rows, mean, NULL);
}

/* ---------------------------------------------------------------- the largest eigenvectors */

typedef struct {
    const double *a, *q;
    double *o;
    size_t d, p;
} mul_ctx;

static void mul_rows(void *arg, size_t lo, size_t hi) { /* o[i, :] = a[i, :] q  (a: d x d, q: d x p) */
    const mul_ctx *c = arg;
    for (size_t i = lo; i < hi; i++) {
        double *o = c->o + i * c->p;
        for (size_t t = 0; t < c->p; t++) o[t] = 0;
        for (size_t k = 0; k < c->d; k++) {
            double aik = c->a[i * c->d + k];
            if (aik == 0) continue;
            const double *q = c->q + k * c->p;
            for (size_t t = 0; t < c->p; t++) o[t] += aik * q[t];
        }
    }
}

/* Modified Gram-Schmidt on the p columns of q (d x p), twice for stability. */
static void orthonormalize(double *q, size_t d, size_t p) {
    double *c = ck_alloc(p * d * sizeof *c); /* the columns, made contiguous */
    for (size_t i = 0; i < d; i++)
        for (size_t t = 0; t < p; t++) c[t * d + i] = q[i * p + t];
    for (int pass = 0; pass < 2; pass++)
        for (size_t t = 0; t < p; t++) {
            double *ct = c + t * d;
            for (size_t u = 0; u < t; u++) {
                const double *cu = c + u * d;
                double dot = 0;
                for (size_t i = 0; i < d; i++) dot += ct[i] * cu[i];
                for (size_t i = 0; i < d; i++) ct[i] -= dot * cu[i];
            }
            double nn = 0;
            for (size_t i = 0; i < d; i++) nn += ct[i] * ct[i];
            nn = ck_sqrt(nn);
            if (nn > 1e-300)
                for (size_t i = 0; i < d; i++) ct[i] /= nn;
        }
    for (size_t i = 0; i < d; i++)
        for (size_t t = 0; t < p; t++) q[i * p + t] = c[t * d + i];
    free(c);
}

static void top_dense(const double *a, size_t d, size_t k, double *values, double *vectors) {
    double *vals = ck_alloc(d * sizeof *vals), *vecs = ck_alloc(d * d * sizeof *vecs);
    ck_eigen(a, d, vals, vecs);
    for (size_t t = 0; t < k; t++) {
        size_t src = d - 1 - t;
        values[t] = vals[src];
        memcpy(vectors + t * d, vecs + src * d, d * sizeof *vecs);
    }
    free(vals);
    free(vecs);
}

/* ck_eigen_top, asking s between the subspace iterations: false (values and vectors untouched) once it says stop. */
static bool top_eigen(const double *a, size_t d, size_t k, int iters, uint64_t seed, double *values, double *vectors,
                      const stopper *s) {
    k = least(k, d);
    if (!k) return true;
    if (d <= 200) {
        top_dense(a, d, k, values, vectors);
        return true;
    }
    size_t p = least(d, k + 16);
    ck_rand r = ck_rand_seed(seed);
    double *q = ck_alloc(d * p * sizeof *q), *o = ck_alloc(d * p * sizeof *o);
    for (size_t i = 0; i < d * p; i++) q[i] = ck_rand_normal(&r);
    orthonormalize(q, d, p);
    /* A Q through float32 dot products (Q is orthonormalised again in float64 every step). */
    float *a32 = ck_alloc(d * d * sizeof *a32), *qt32 = ck_alloc(p * d * sizeof *qt32), *o32 = ck_alloc(d * p * sizeof *o32);
    for (size_t i = 0; i < d * d; i++) a32[i] = (float)a[i];
    for (int it = 0; it < iters; it++) {
        if (stopped(s)) {
            free(a32), free(qt32), free(o32), free(q), free(o);
            return false;
        }
        for (size_t i = 0; i < d; i++)
            for (size_t t = 0; t < p; t++) qt32[t * d + i] = (float)q[i * p + t];
        ck_vec_scores(a32, d, d, qt32, p, o32);
        for (size_t i = 0; i < d * p; i++) q[i] = (double)o32[i];
        orthonormalize(q, d, p);
    }
    free(a32);
    free(qt32);
    free(o32);
    /* Rayleigh-Ritz: B = Q^T A Q, this product in float64. */
    mul_ctx mc = {a, q, o, d, p};
    ck_parallel(d, 0, mul_rows, &mc);
    double *bm = ck_alloc(p * p * sizeof *bm);
    for (size_t s = 0; s < p; s++)
        for (size_t t = 0; t < p; t++) {
            double acc = 0;
            for (size_t i = 0; i < d; i++) acc += q[i * p + s] * o[i * p + t];
            bm[s * p + t] = acc;
        }
    for (size_t s = 0; s < p; s++)
        for (size_t t = 0; t < s; t++) bm[s * p + t] = bm[t * p + s] = 0.5 * (bm[s * p + t] + bm[t * p + s]);
    double *vals = ck_alloc(p * sizeof *vals), *vecs = ck_alloc(p * p * sizeof *vecs);
    ck_eigen(bm, p, vals, vecs);
    for (size_t t = 0; t < k; t++) {
        size_t src = p - 1 - t;
        double *v = vectors + t * d, nn = 0;
        values[t] = vals[src];
        for (size_t i = 0; i < d; i++) {
            double acc = 0;
            for (size_t s = 0; s < p; s++) acc += q[i * p + s] * vecs[src * p + s];
            v[i] = acc;
            nn += acc * acc;
        }
        nn = ck_sqrt(nn);
        if (nn > 0)
            for (size_t i = 0; i < d; i++) v[i] /= nn;
    }
    free(vals);
    free(vecs);
    free(bm);
    free(q);
    free(o);
    return true;
}

void ck_eigen_top(const double *a, size_t d, size_t k, int iters, uint64_t seed, double *values, double *vectors) {
    top_eigen(a, d, k, iters, seed, values, vectors, NULL);
}

/* ---------------------------------------------------------------- PCA */

bool ck_pca_fit(ck_pca *p, const float *x, size_t n, size_t dim, size_t k, const ck_pca_how *how) {
    static const ck_pca_how plain;
    if (!how) how = &plain;
    stopper s = {how->stop, how->stop_ctx};
    k = least(k, least(n, dim));
    *p = (ck_pca){k, dim, ck_calloc(dim + 1, sizeof(double)), ck_calloc(k * dim + 1, sizeof(double)), ck_calloc(k + 1, sizeof(double))};
    for (size_t r = 0; r < n; r++)
        for (size_t c = 0; c < dim; c++) p->mean[c] += x[r * dim + c];
    for (size_t c = 0; c < dim; c++) p->mean[c] /= (double)(n ? n : 1);
    if (!k) return true;
    double *cov = covariance(x, dim, NULL, n, p->mean, &s), *vals = ck_alloc(k * sizeof *vals);
    bool ok = cov && top_eigen(cov, dim, k, 40, how->seed ? how->seed : 42, vals, p->components, &s);
    double denom = n > 1 ? (double)(n - 1) : 1;
    for (size_t t = 0; ok && t < k; t++) {
        double *comp = p->components + t * dim;
        p->variances[t] = ck_fmax(vals[t], 0) / denom;
        size_t best = 0;
        for (size_t c = 1; c < dim; c++)
            if (ck_fabs(comp[c]) > ck_fabs(comp[best])) best = c;
        if (comp[best] < 0)
            for (size_t c = 0; c < dim; c++) comp[c] = -comp[c];
    }
    free(cov), free(vals);
    if (ok) return true;
    ck_pca_free(p);
    return ck_fail("Finding the main directions was stopped");
}

/* Through float32 products, with the mean's part taken off afterwards in float64. */
float *ck_pca_apply(const ck_pca *p, const float *x, size_t n) {
    size_t k = p->k, d = p->dim;
    float *out = ck_calloc(n * k + 1, sizeof *out);
    if (!n || !k) return out;
    float *c32 = ck_alloc(k * d * sizeof *c32);
    double *off = ck_calloc(k, sizeof *off);
    for (size_t t = 0; t < k; t++)
        for (size_t j = 0; j < d; j++) {
            c32[t * d + j] = (float)p->components[t * d + j];
            off[t] += p->mean[j] * (double)c32[t * d + j];
        }
    ck_vec_scores(x, n, d, c32, k, out);
    for (size_t i = 0; i < n; i++)
        for (size_t t = 0; t < k; t++) out[i * k + t] = (float)((double)out[i * k + t] - off[t]);
    free(c32), free(off);
    return out;
}

void ck_pca_free(ck_pca *p) {
    free(p->mean), free(p->components), free(p->variances);
    *p = (ck_pca){0};
}
