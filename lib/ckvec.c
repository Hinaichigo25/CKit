/* ckvec.c - see ckvec.h. Built with -ffp-contract=off like ckmath.c, so no processor joins a multiply and an add. */
#include "ckvec.h"

#include "ckmath.h"
#include "ckparallel.h"

#ifdef CK_X86_SIMD
#include <immintrin.h>
#define F16C __attribute__((target("avx,f16c")))
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>

float ck_vec_unit(float *v, size_t dim) {
    double sum = 0;
    for (size_t i = 0; i < dim; i++) sum += (double)v[i] * v[i];
    if (!(sum > 0)) return 0;
    double len = sqrt(sum);
    float by = (float)(1 / len);
    for (size_t i = 0; i < dim; i++) v[i] *= by;
    return (float)len;
}

/* ---- half-size numbers ---- */

static float half_one(uint16_t h) {
    uint32_t sign = (uint32_t)(h & 0x8000) << 16, e = (h >> 10) & 31, m = h & 1023, bits;
    if (e == 31) bits = sign | 0x7f800000u | m << 13;
    else if (e) bits = sign | (e + 112) << 23 | m << 13;
    else if (!m) bits = sign;
    else { /* below the smallest ordinary one */
        int shift = __builtin_clz(m) - 21;
        bits = sign | (uint32_t)(113 - shift) << 23 | ((m << shift) & 1023) << 13;
    }
    float f;
    memcpy(&f, &bits, sizeof f);
    return f;
}
static uint16_t to_half_one(float f) {
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    uint32_t sign = bits >> 16 & 0x8000, m = bits & 0x7fffff;
    int e = (int)(bits >> 23 & 255) - 127;
    if (e == 128) return (uint16_t)(sign | 0x7c00 | (m ? 0x200 | m >> 13 : 0)); /* infinity, or not a number */
    if (e > 15) return (uint16_t)(sign | 0x7c00);
    if (e < -25) return (uint16_t)sign;
    uint32_t all = m | 0x800000, drop = e >= -14 ? 13 : (uint32_t)(-1 - e), kept = all >> drop, rest = all & ((1u << drop) - 1), mid = 1u << (drop - 1);
    uint32_t out = e >= -14 ? (uint32_t)(e + 15) << 10 | (kept & 1023) : kept;
    if (rest > mid || (rest == mid && (out & 1))) out++; /* to the nearest, a tie to the even one; carries into the exponent rightly */
    return (uint16_t)(sign | out);
}
#ifdef CK_X86_SIMD
F16C static void half_to_float_fast(const uint16_t *from, float *to, size_t n) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) _mm256_storeu_ps(to + i, _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(from + i))));
    for (; i < n; i++) to[i] = half_one(from[i]);
}
F16C static void float_to_half_fast(const float *from, uint16_t *to, size_t n) {
    size_t i = 0;
    for (; i + 8 <= n; i += 8) _mm_storeu_si128((__m128i *)(to + i), _mm256_cvtps_ph(_mm256_loadu_ps(from + i), _MM_FROUND_TO_NEAREST_INT | _MM_FROUND_NO_EXC));
    for (; i < n; i++) to[i] = to_half_one(from[i]);
}
static bool fast(void) { return __builtin_cpu_supports("avx") && __builtin_cpu_supports("f16c"); }
#else
static void half_to_float_fast(const uint16_t *from, float *to, size_t n) {
    for (size_t i = 0; i < n; i++) to[i] = half_one(from[i]);
}
static void float_to_half_fast(const float *from, uint16_t *to, size_t n) {
    for (size_t i = 0; i < n; i++) to[i] = to_half_one(from[i]);
}
static bool fast(void) { return false; }
#endif
static bool slow_only; /* for the test: the way of a processor without F16C */
void ck_vec_slow_(bool on) { slow_only = on; }
void ck_half_to_float(const uint16_t *from, float *to, size_t n) {
    if (fast() && !slow_only) half_to_float_fast(from, to, n);
    else
        for (size_t i = 0; i < n; i++) to[i] = half_one(from[i]);
}
void ck_float_to_half(const float *from, uint16_t *to, size_t n) {
    if (fast() && !slow_only) float_to_half_fast(from, to, n);
    else
        for (size_t i = 0; i < n; i++) to[i] = to_half_one(from[i]);
}

/* ---- scores ---- */

/* ck_dotf's 16 running sums and its order of adding them up, with the row widened on the way. */
#ifdef CK_X86_SIMD
F16C static float dot_half(const uint16_t *row, const float *q, size_t n) {
    __m256 s01 = _mm256_setzero_ps(), s23 = s01;
    size_t i = 0;
#define WIDE(k) _mm256_cvtph_ps(_mm_loadu_si128((const __m128i *)(row + i + (k))))
    for (; i + 16 <= n; i += 16) {
        s01 = _mm256_add_ps(s01, _mm256_mul_ps(WIDE(0), _mm256_loadu_ps(q + i)));
        s23 = _mm256_add_ps(s23, _mm256_mul_ps(WIDE(8), _mm256_loadu_ps(q + i + 8)));
    }
#undef WIDE
    __m128 x = _mm_add_ps(_mm256_castps256_ps128(s01), _mm256_extractf128_ps(s01, 1));
    __m128 y = _mm_add_ps(_mm256_castps256_ps128(s23), _mm256_extractf128_ps(s23, 1));
    __m128 t = _mm_add_ps(x, y);
    t = _mm_add_ps(t, _mm_movehl_ps(t, t));
    float r = _mm_cvtss_f32(_mm_add_ss(t, _mm_shuffle_ps(t, t, 1)));
    for (; i < n; i++) r += half_one(row[i]) * q[i];
    return r;
}
#else
static float dot_half(const uint16_t *row, const float *q, size_t n) {
    float r = 0;
    for (size_t i = 0; i < n; i++) r += half_one(row[i]) * q[i];
    return r;
}
#endif

typedef struct scan {
    const float *rows, *q;
    const uint16_t *half;
    float *out;
    size_t dim, nq;
} scan;
static void some(void *ctx, size_t from, size_t to) {
    const scan *s = ctx;
    bool direct = s->half && s->nq == 1 && fast() && !slow_only;
    float *wide = s->half && !direct ? ck_alloc(s->dim * sizeof *wide) : NULL;
    for (size_t r = from; r < to; r++) {
        if (direct) {
            s->out[r] = dot_half(s->half + r * s->dim, s->q, s->dim);
            continue;
        }
        const float *row = s->rows + r * s->dim; /* several questions: widen a half-size row once */
        if (s->half) ck_half_to_float(s->half + r * s->dim, wide, s->dim), row = wide;
        for (size_t j = 0; j < s->nq; j++) s->out[r * s->nq + j] = ck_dotf(row, s->q + j * s->dim, s->dim);
    }
    free(wide);
}
static void scores(const scan *s, size_t n) {
    if (!n || !s->nq) return;
    size_t work = n * s->dim * s->nq, piece = 262144 / (s->dim * s->nq + 1) + 1; /* a piece takes some tens of microseconds */
    if (work < 2000000) some((void *)s, 0, n); /* waking threads would cost more than they save */
    else ck_parallel(n, piece, some, (void *)s);
}
void ck_vec_scores(const float *rows, size_t n, size_t dim, const float *questions, size_t nq, float *out) {
    scores(&(scan){.rows = rows, .q = questions, .out = out, .dim = dim, .nq = nq}, n);
}
void ck_vec_scores_half(const uint16_t *rows, size_t n, size_t dim, const float *questions, size_t nq, float *out) {
    scores(&(scan){.half = rows, .q = questions, .out = out, .dim = dim, .nq = nq}, n);
}

/* ---- the best ---- */

/* a is worse than b: a lower score, or the same score further back. */
static bool worse(ck_vec_hit a, ck_vec_hit b) { return a.score < b.score || (a.score == b.score && a.at > b.at); }
static void sink(ck_vec_hit *h, size_t n, size_t i) { /* the worst stays on top */
    for (;;) {
        size_t l = 2 * i + 1, r = l + 1, w = i;
        if (l < n && worse(h[l], h[w])) w = l;
        if (r < n && worse(h[r], h[w])) w = r;
        if (w == i) return;
        ck_vec_hit t = h[i];
        h[i] = h[w], h[w] = t, i = w;
    }
}
size_t ck_vec_top(const float *scores, size_t n, size_t step, size_t k, ck_vec_hit *out) {
    size_t have = 0;
    if (!k) return 0;
    for (size_t i = 0; i < n; i++) {
        ck_vec_hit x = {i, scores[i * step]};
        if (x.score != x.score) continue;
        if (have < k) {
            out[have++] = x;
            if (have == k)
                for (size_t j = k / 2; j-- > 0;) sink(out, k, j);
        } else if (worse(out[0], x)) out[0] = x, sink(out, k, 0);
    }
    if (have < k)
        for (size_t j = have / 2; j-- > 0;) sink(out, have, j);
    for (size_t left = have; left > 1;) { /* the worst to the back, again and again */
        ck_vec_hit t = out[0];
        out[0] = out[--left], out[left] = t;
        sink(out, left, 0);
    }
    return have;
}
