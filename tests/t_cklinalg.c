#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cklinalg.h"
#include "ckmath.h"
#include "ckparallel.h"
#include "cktime.h"
#include "ckvec.h"

#include <stdlib.h>
#include <string.h>

void ck_mat_plain_(bool on);

static float *noise(size_t n, uint64_t seed) {
    ck_rand r = ck_rand_seed(seed);
    float *v = ck_alloc((n + 1) * sizeof *v);
    for (size_t i = 0; i < n; i++) v[i] = (float)ck_rand_normal(&r);
    return v;
}
/* How far off the worst value is from the same product in float64, as a part of what was added up */
static double worst(const float *a, size_t m, size_t k, const float *b, size_t n, const float *got) {
    double most = 0;
    for (size_t i = 0; i < m; i++)
        for (size_t j = 0; j < n; j++) {
            double s = 0, size = 1e-30;
            for (size_t p = 0; p < k; p++) s += (double)a[i * k + p] * b[j * k + p], size += ck_fabs((double)a[i * k + p] * b[j * k + p]);
            most = ck_fmax(most, ck_fabs(s - got[i * n + j]) / size);
        }
    return most;
}
static const size_t sizes[][3] = {{1, 1, 1}, {3, 5, 7}, {4, 16, 16}, {5, 700, 33}, {13, 641, 100}, {70, 64, 1000}, {200, 330, 257}, {2, 0, 3}};
enum { SIZES = sizeof sizes / sizeof *sizes };

static bool say_yes(void *ctx) { return ++*(int *)ctx > 3; }

/* a times a vector is that vector times its value, and all vectors are at right angles and of length 1 */
static double eigen_off(const double *a, size_t n, const double *vals, const double *vecs, size_t k) {
    double most = 0;
    for (size_t t = 0; t < k; t++) {
        for (size_t i = 0; i < n; i++) {
            double s = 0;
            for (size_t j = 0; j < n; j++) s += a[i * n + j] * vecs[t * n + j];
            most = ck_fmax(most, ck_fabs(s - vals[t] * vecs[t * n + i]));
        }
        for (size_t u = 0; u <= t; u++) {
            double s = 0;
            for (size_t j = 0; j < n; j++) s += vecs[t * n + j] * vecs[u * n + j];
            most = ck_fmax(most, ck_fabs(s - (t == u)));
        }
    }
    return most;
}

CTEST_SUITE("tables") {
    CTEST("products, with and without the fast instructions") {
        for (int plain = 0; plain < 2; plain++) {
            ck_mat_plain_(plain);
            for (int s = 0; s < SIZES; s++) {
                size_t m = sizes[s][0], k = sizes[s][1], n = sizes[s][2];
                float *a = noise(m * k, 1), *b = noise(n * k, 2), *bt = ck_alloc((n * k + 1) * sizeof *bt), *c = noise(m * n, 3), *d = ck_alloc((m * n + 1) * sizeof *d);
                d[m * n] = 5;
                ck_mat_mul_t(a, m, k, b, n, d);
                CHECK(worst(a, m, k, b, n, d) < 1e-6 && d[m * n] == 5);
                for (size_t i = 0; i < n; i++)
                    for (size_t j = 0; j < k; j++) bt[j * n + i] = b[i * k + j];
                float *before = noise(m * n, 3);
                ck_mat_add(a, bt, c, m, k, n);
                double off = 0;
                for (size_t i = 0; i < m * n; i++) off = ck_fmax(off, ck_fabs((double)c[i] - before[i] - d[i]) / (1 + ck_sqrt((double)k)));
                CHECK(off < 1e-5);
                free(a), free(b), free(bt), free(c), free(d), free(before);
            }
        }
        ck_mat_plain_(false);
    }
    CTEST("tiles: any part of the table, of picked rows, beside what is there") {
        enum { M = 53, K = 650, STRIDE = 660 };
        float *m = noise(M * STRIDE, 4), *whole = ck_alloc(M * M * sizeof *whole), *flat = ck_alloc(M * K * sizeof *flat), tile[20 * 64];
        int pick[M];
        for (int i = 0; i < M; i++) pick[i] = M - 1 - i;
        for (int plain = 0; plain < 2; plain++) {
            ck_mat_plain_(plain);
            for (int picked = 0; picked < 2; picked++) {
                ck_panels p;
                ck_panels_make(&p, m, STRIDE, picked ? pick : NULL, M, K);
                for (int i = 0; i < M; i++) memcpy(flat + i * K, m + (picked ? pick[i] : i) * STRIDE, K * sizeof *flat);
                ck_panels_dot(&p, 0, M, &p, 0, M, whole, M);
                CHECK(worst(flat, M, K, flat, M, whole) < 1e-6);
                for (size_t i = 0; i < 20 * 64; i++) tile[i] = 7;
                ck_panels_dot(&p, 5, 20, &p, 16, 37, tile, 64);
                int wrong = 0;
                for (size_t i = 0; i < 20; i++)
                    for (size_t j = 0; j < 64; j++) wrong += tile[i * 64 + j] != (j < 37 ? whole[(5 + i) * M + 16 + j] : 7);
                CHECK_EQ_INT(wrong, 0);
                ck_panels_free(&p);
            }
        }
        ck_mat_plain_(false);
        free(m), free(whole), free(flat);
    }
    CTEST("speed (shown, not judged)") {
        size_t m = 6000, n = 6000;
        for (size_t k = 64; k <= 1024; k *= 16) {
            float *a = noise(m * k, 1), *out = ck_alloc(m * n * sizeof *out);
            for (size_t i = 0; i < m * n; i++) out[i] = 1; /* so that Windows has handed the memory out before the clock runs */
            double t0 = ck_seconds();
            ck_vec_scores(a, m, k, a, n, out);
            double t1 = ck_seconds();
            ck_mat_mul_t(a, m, k, a, n, out);
            double t2 = ck_seconds();
            printf("  %zu numbers a row: ck_vec_scores %.0f ms, ck_mat_mul_t %.0f ms\n", k, (t1 - t0) * 1e3, (t2 - t1) * 1e3);
            free(a), free(out);
        }
    }
}

CTEST_SUITE("eigenvectors and main directions") {
    CTEST("eigenvectors") {
        double two[4] = {2, 1, 1, 2}, v2[2], w2[4];
        ck_eigen(two, 2, v2, w2);
        CHECK_NEAR(v2[0], 1, 1e-14);
        CHECK_NEAR(v2[1], 3, 1e-14);
        for (size_t n = 1; n <= 120; n = n * 3 + 1) {
            float *x = noise(n * n, n);
            double *a = ck_calloc(n * n, sizeof *a), *vals = ck_alloc(n * sizeof *vals), *vecs = ck_alloc(n * n * sizeof *vecs), *off = ck_calloc(n, sizeof *off);
            for (size_t i = 0; i < n; i++)
                for (size_t j = 0; j < n; j++) a[i * n + j] = (double)x[i * n + j] + x[j * n + i];
            ck_eigen(a, n, vals, vecs);
            CHECK(eigen_off(a, n, vals, vecs, n) < 1e-11);
            for (size_t i = 1; i < n; i++) CHECK(vals[i - 1] <= vals[i]);
            double *diag = ck_alloc(n * sizeof *diag);
            for (size_t i = 0; i < n; i++)
                for (size_t j = 0; j < n; j++) {
                    if (i > j + 1 || j > i + 1) a[i * n + j] = 0;
                    if (i == j) diag[i] = a[i * n + j];
                    if (j == i + 1) off[i] = a[i * n + j];
                }
            ck_eigen_tridiag(diag, off, n, vals, vecs);
            CHECK(eigen_off(a, n, vals, vecs, n) < 1e-11);
            free(x), free(a), free(vals), free(vecs), free(off), free(diag);
        }
    }
    CTEST("the largest ones, and the directions rows differ in") {
        enum { N = 900, D = 260, K = 3 }; /* three directions with their own strengths, and a little noise */
        float *f = noise(N * K, 1), *dir = noise(K * D, 2), *x = noise(N * D, 3);
        static const float strength[K] = {9, 5, 2};
        for (int i = 0; i < K; i++) { /* at right angles, length 1 */
            for (int u = 0; u < i; u++) {
                float dot = ck_dotf(dir + i * D, dir + u * D, D);
                for (int c = 0; c < D; c++) dir[i * D + c] -= dot * dir[u * D + c];
            }
            ck_vec_unit(dir + i * D, D);
        }
        for (int r = 0; r < N; r++)
            for (int c = 0; c < D; c++) {
                x[r * D + c] = x[r * D + c] * 0.01f + (float)c * 0.1f;
                for (int i = 0; i < K; i++) x[r * D + c] += f[r * K + i] * strength[i] * dir[i * D + c];
            }
        ck_pca p, q;
        CHECK(ck_pca_fit(&p, x, N, D, K, NULL) && p.k == K && p.dim == D);
        for (int i = 0; i < K; i++) {
            double dot = 0, big = 0;
            for (int c = 0; c < D; c++) {
                double v = p.components[i * D + c];
                dot += v * dir[i * D + c];
                if (ck_fabs(v) > ck_fabs(big)) big = v;
            }
            CHECK(ck_fabs(dot) > 0.99 && big > 0);
            CHECK_NEAR(ck_sqrt(p.variances[i]) / strength[i], 1, 0.1);
        }
        float *small = ck_pca_apply(&p, x, N);
        for (int i = 0; i < K; i++) { /* the new numbers are around 0, and differ as much as was said */
            double sum = 0, sq = 0;
            for (int r = 0; r < N; r++) sum += small[r * K + i], sq += (double)small[r * K + i] * small[r * K + i];
            CHECK(ck_fabs(sum / N) < 1e-4);
            CHECK_NEAR(sq / (N - 1) / p.variances[i], 1, 1e-4);
        }
        CHECK(ck_pca_fit(&q, x, N, D, K, &(ck_pca_how){.seed = 42}) && !memcmp(p.components, q.components, K * D * sizeof(double)));
        ck_pca_free(&q);
        int asked = 0;
        CHECK(!ck_pca_fit(&q, x, N, D, K, &(ck_pca_how){.stop = say_yes, .stop_ctx = &asked}) && !q.components && asked == 4);

        double *cov = ck_covariance(x, D, NULL, N, p.mean), *all = ck_alloc(D * D * sizeof *all), vals[D], top[K], *vecs = ck_alloc(K * D * sizeof *vecs);
        ck_eigen(cov, D, vals, all);
        ck_eigen_top(cov, D, K, 40, 7, top, vecs);
        for (int i = 0; i < K; i++) CHECK_NEAR(top[i] / vals[D - 1 - i], 1, 1e-6);
        free(cov), free(all), free(vecs), free(small), ck_pca_free(&p);

        CHECK(ck_pca_fit(&p, x, 2, D, 50, NULL) && p.k == 2); /* no more directions than rows */
        ck_pca_free(&p);
        CHECK(ck_pca_fit(&p, x, 0, D, 50, NULL) && p.k == 0);
        small = ck_pca_apply(&p, x, 0);
        free(small), ck_pca_free(&p);
        free(f), free(dir), free(x);
    }
}
CTEST_MAIN()
