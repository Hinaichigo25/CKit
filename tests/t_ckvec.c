#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckmath.h"
#include "ckvec.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

void ck_vec_slow_(bool on); /* the way of a processor without F16C */

static uint32_t bits(float f) {
    uint32_t u;
    memcpy(&u, &f, sizeof u);
    return u;
}
static float from_bits(uint32_t u) {
    float f;
    memcpy(&f, &u, sizeof f);
    return f;
}
static float *random_rows(ck_rand *r, size_t count) {
    float *v = ck_alloc(count * sizeof *v);
    for (size_t i = 0; i < count; i++) v[i] = (float)ck_rand_between(r, -1, 1);
    return v;
}

CTEST_SUITE("vec") {
    CTEST("length 1") {
        float v[3] = {3, 0, 4}, zero[4] = {0}, tiny[2] = {1e-30f, 0}, one[1] = {-2};
        CHECK_NEAR(ck_vec_unit(v, 3), 5, 1e-6);
        CHECK_NEAR(v[0], 0.6, 1e-6);
        CHECK_NEAR(v[2], 0.8, 1e-6);
        CHECK_NEAR(ck_vec_unit(zero, 4), 0, 0);
        CHECK(zero[0] == 0 && zero[3] == 0);
        CHECK(ck_vec_unit(tiny, 2) > 0);
        CHECK_NEAR(tiny[0], 1, 1e-6);
        CHECK_NEAR(ck_vec_unit(one, 1), 2, 0);
        CHECK_NEAR(one[0], -1, 0);
        CHECK_NEAR(ck_vec_unit(v, 0), 0, 0);
    }
    CTEST("half-size numbers: every one of them there and back, both ways of doing it") {
        static uint16_t all[65536], back[65536];
        static float wide[65536], slow[65536];
        for (int i = 0; i < 65536; i++) all[i] = (uint16_t)i;
        ck_half_to_float(all, wide, 65536);
        ck_vec_slow_(true), ck_half_to_float(all, slow, 65536), ck_vec_slow_(false);
        int differ = 0; /* what is not a number may keep other bits: the processor marks every one of them as quiet */
        for (int i = 0; i < 65536; i++) differ += isnan(wide[i]) ? !isnan(slow[i]) : bits(wide[i]) != bits(slow[i]);
        CHECK_EQ_INT(differ, 0);
        CHECK_NEAR(wide[0x3c00], 1, 0);
        CHECK_NEAR(wide[0xc000], -2, 0);
        CHECK_NEAR(wide[0x0001], ldexp(1, -24), 0);
        CHECK_NEAR(wide[0x7bff], 65504, 0);
        CHECK(isinf(wide[0x7c00]) && wide[0xfc00] < 0 && isnan(wide[0x7e00]));
        CHECK_EQ_INT(bits(wide[0x8000]), 0x80000000u);
        ck_float_to_half(wide, back, 65536);
        int wrong = 0;
        for (int i = 0; i < 65536; i++) wrong += back[i] != all[i] && !isnan(wide[i]);
        CHECK_EQ_INT(wrong, 0);
        ck_vec_slow_(true), ck_float_to_half(wide, back, 65536), ck_vec_slow_(false);
        for (int i = 0; i < 65536; i++) wrong += back[i] != all[i] && !isnan(wide[i]);
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("to half-size rounds the same both ways, for every kind of number") {
        enum { N = 400003 };
        float *f = ck_alloc(N * sizeof *f);
        uint16_t *a = ck_alloc(N * sizeof *a), *b = ck_alloc(N * sizeof *b);
        ck_rand r = ck_rand_seed(7);
        for (int i = 0; i < N; i++) f[i] = from_bits((uint32_t)ck_rand_next(&r));
        const float edge[] = {65504, 65519.99f, 65520, 1e9f, -1e9f, 6.1e-5f, 5.96e-8f, 2.98e-8f, 2.9802322e-8f, 2.9802326e-8f, 1e-10f, 0, -0.0f,
                              1.00048828125f, 1.000732421875f, 0.33333334f, (float)INFINITY, -(float)INFINITY};
        memcpy(f, edge, sizeof edge);
        ck_float_to_half(f, a, N);
        ck_vec_slow_(true), ck_float_to_half(f, b, N), ck_vec_slow_(false);
        int wrong = 0;
        for (int i = 0; i < N; i++) wrong += a[i] != b[i] && !isnan(f[i]);
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(a[0], 0x7bff);
        CHECK_EQ_INT(a[1], 0x7bff); /* just under halfway to the next step */
        CHECK_EQ_INT(a[2], 0x7c00); /* halfway: up, to infinity */
        CHECK_EQ_INT(a[3], 0x7c00);
        CHECK_EQ_INT(a[4], 0xfc00);
        CHECK_EQ_INT(a[8], 0x0000); /* exactly half the smallest: to the even one, 0 */
        CHECK_EQ_INT(a[9], 0x0001);
        CHECK_EQ_INT(a[10], 0);
        CHECK_EQ_INT(a[12], 0x8000);
        CHECK_EQ_INT(a[13], 0x3c00); /* a tie goes to the even one */
        CHECK_EQ_INT(a[14], 0x3c01);
        free(f), free(a), free(b);
    }
    CTEST("scores are ck_dotf's to the last bit, from whole and half-size rows, alone or on every core") {
        ck_rand r = ck_rand_seed(3);
        const size_t dims[] = {1, 7, 16, 31, 768}, counts[] = {1, 5, 4000};
        int wrong = 0;
        for (int d = 0; d < 5; d++)
            for (int c = 0; c < 3; c++)
                for (size_t nq = 1; nq <= 3; nq += 2) {
                    size_t dim = dims[d], n = counts[c];
                    float *rows = random_rows(&r, n * dim), *q = random_rows(&r, nq * dim), *wide = ck_alloc(n * dim * sizeof *wide);
                    float *out = ck_alloc(n * nq * sizeof *out), *out2 = ck_alloc(n * nq * sizeof *out2), *out3 = ck_alloc(n * nq * sizeof *out3);
                    uint16_t *half = ck_alloc(n * dim * sizeof *half);
                    ck_float_to_half(rows, half, n * dim), ck_half_to_float(half, wide, n * dim);
                    ck_vec_scores(rows, n, dim, q, nq, out);
                    ck_vec_scores_half(half, n, dim, q, nq, out2);
                    ck_vec_slow_(true), ck_vec_scores_half(half, n, dim, q, nq, out3), ck_vec_slow_(false);
                    for (size_t i = 0; i < n; i++)
                        for (size_t j = 0; j < nq; j++) {
                            wrong += bits(out[i * nq + j]) != bits(ck_dotf(rows + i * dim, q + j * dim, dim));
                            wrong += bits(out2[i * nq + j]) != bits(ck_dotf(wide + i * dim, q + j * dim, dim));
                            wrong += bits(out3[i * nq + j]) != bits(out2[i * nq + j]);
                        }
                    free(rows), free(q), free(wide), free(out), free(out2), free(out3), free(half);
                }
        CHECK_EQ_INT(wrong, 0);
        float none = 5;
        ck_vec_scores(NULL, 0, 8, &none, 1, &none), ck_vec_scores_half(NULL, 4, 8, &none, 0, &none);
        CHECK_NEAR(none, 5, 0);
    }
    CTEST("the best few, in order") {
        const float s[] = {0.1f, 0.9f, 0.5f, 0.9f, -1, (float)NAN, 0.7f, 0.5f};
        ck_vec_hit h[10];
        CHECK_EQ_INT((int)ck_vec_top(s, 8, 1, 3, h), 3);
        CHECK(h[0].at == 1 && h[1].at == 3 && h[2].at == 6);
        CHECK_NEAR(h[2].score, 0.7, 1e-6);
        CHECK_EQ_INT((int)ck_vec_top(s, 8, 1, 10, h), 7); /* fewer than asked for; what is not a number is left out */
        const size_t want[] = {1, 3, 6, 2, 7, 0, 4};
        for (int i = 0; i < 7; i++) CHECK_EQ_INT((int)h[i].at, (int)want[i]);
        CHECK_EQ_INT((int)ck_vec_top(s, 8, 1, 1, h), 1);
        CHECK_EQ_INT((int)h[0].at, 1);
        CHECK_EQ_INT((int)ck_vec_top(s, 8, 1, 0, h), 0);
        CHECK_EQ_INT((int)ck_vec_top(s, 0, 1, 3, h), 0);
        CHECK_EQ_INT((int)ck_vec_top(s, 4, 2, 2, h), 2); /* every second one: 0.1 0.5 -1 0.7 */
        CHECK(h[0].at == 3 && h[1].at == 1);
    }
    CTEST("the best of many are those a full sort gives") {
        enum { N = 50000, K = 100 };
        ck_rand r = ck_rand_seed(11);
        float *s = ck_alloc(N * sizeof *s);
        for (int i = 0; i < N; i++) s[i] = (float)(ck_rand_below(&r, 2000)) / 2000; /* many equal ones */
        ck_vec_hit h[K];
        CHECK_EQ_INT((int)ck_vec_top(s, N, 1, K, h), K);
        int wrong = 0;
        for (int i = 1; i < K; i++) wrong += !(h[i - 1].score > h[i].score || (h[i - 1].score == h[i].score && h[i - 1].at < h[i].at));
        int better = 0; /* nothing left out beats the last one */
        for (int i = 0; i < N; i++) better += s[i] > h[K - 1].score || (s[i] == h[K - 1].score && (size_t)i < h[K - 1].at);
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(better, K - 1);
        free(s);
    }
}
CTEST_MAIN()
