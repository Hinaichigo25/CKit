/* ckmath.h - numbers. First everything from C's math.h, under the same names with ck_ in front: ck_sin, ck_pow,
   ck_floor. Only log has another name, ck_ln. Then what math.h lacks: lerp, clamp, easing, whole numbers, averages,
   chance. README.md has the speeds: far faster than gcc 13's, with gcc 14 some are faster and some slower.

   Names without a letter take a double, names ending in f take a float: ck_sin(double), ck_sinf(float).
   The functions in ckmath.c give the same answer to the last digit on every PC and with every compiler, which C's
   own don't. Most are off by at most 0.6 of the last digit's step, and nearly all by at most 1.2 (a perfect one: 0.5);
   tests/t_ckmath.c has the limit of each. Unlike C's they never set errno.

   Not here, use C's: isnan, isinf, isfinite, signbit, nan, remquo, nexttoward and everything for long double. */
#ifndef CKIT_CKMATH_H
#define CKIT_CKMATH_H

#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(CK_NO_X86_SIMD)
#define CK_X86_SIMD 1
#include <emmintrin.h>
#endif

#define CK_PI 3.14159265358979323846
#define CK_TAU 6.28318530717958647693 /* a whole turn, 2 pi */
#define CK_E 2.71828182845904523536
#define CK_SQRT2 1.41421356237309504880
#define CK_LN2 0.69314718055994530942
#define CK_LN10 2.30258509299404568402

/* ==== What math.h has ==== */

/* ---- Powers and logarithms ---- */
double ck_exp(double x);   /* e^x */
double ck_exp2(double x);  /* 2^x */
double ck_exp10(double x); /* 10^x, exact for whole x from 0 to 22 */
double ck_expm1(double x); /* e^x - 1, also exact for tiny x */
double ck_ln(double x);    /* C's log, the natural one. ck_log writes to the log file (cklog.h). */
double ck_log2(double x);
double ck_log10(double x);
double ck_log1p(double x); /* log(1 + x), also exact for tiny x */
double ck_pow(double x, double y);
double ck_cbrt(double x);
double ck_hypot(double x, double y); /* sqrt(x*x + y*y), also when x*x would be too large */
float ck_expf(float x);
float ck_exp2f(float x);
float ck_exp10f(float x);
float ck_expm1f(float x);
float ck_lnf(float x);
float ck_log2f(float x);
float ck_log10f(float x);
float ck_log1pf(float x);
float ck_powf(float x, float y);
float ck_cbrtf(float x);
float ck_hypotf(float x, float y);

/* ---- Angles, in radians ---- */
double ck_sin(double x);
double ck_cos(double x);
double ck_tan(double x);
void ck_sincos(double x, double *s, double *c); /* both for the price of one */
double ck_sinpi(double x);                      /* sin(pi x): exactly 0, 1 or -1 where it should be */
double ck_cospi(double x);
double ck_asin(double x);
double ck_acos(double x);
double ck_atan(double x);
double ck_atan2(double y, double x); /* the direction of the point (x, y) */
double ck_sinh(double x);
double ck_cosh(double x);
double ck_tanh(double x);
double ck_asinh(double x);
double ck_acosh(double x);
double ck_atanh(double x);
float ck_sinf(float x);
float ck_cosf(float x);
float ck_tanf(float x);
void ck_sincosf(float x, float *s, float *c);
float ck_sinpif(float x);
float ck_cospif(float x);
float ck_asinf(float x);
float ck_acosf(float x);
float ck_atanf(float x);
float ck_atan2f(float y, float x);
float ck_sinhf(float x);
float ck_coshf(float x);
float ck_tanhf(float x);
float ck_asinhf(float x);
float ck_acoshf(float x);
float ck_atanhf(float x);

/* ---- Statistics ---- */
double ck_erf(double x);
double ck_erfc(double x);   /* 1 - erf(x), also exact where that is tiny */
double ck_tgamma(double x); /* (x - 1)! */
double ck_lgamma(double x); /* log(|tgamma(x)|). Below 0, where the result is close to 0, its last digits are wrong (C's too) */
float ck_erff(float x);
float ck_erfcf(float x);
float ck_tgammaf(float x);
float ck_lgammaf(float x);

/* ---- Remainders ---- */
double ck_fmod(double x, double y);      /* has the sign of x; ck_wrap never goes below its range */
double ck_remainder(double x, double y); /* to the nearest multiple */
float ck_fmodf(float x, float y);
float ck_remainderf(float x, float y);
double ck_fma(double x, double y, double z); /* x*y + z, rounded once. gcc 13's own is sometimes wrong */
float ck_fmaf(float x, float y, float z);

/* ---- One or a few instructions ---- */
static inline uint64_t ck_bits_(double x) {
    uint64_t b;
    memcpy(&b, &x, sizeof b);
    return b;
}
static inline double ck_from_bits_(uint64_t b) {
    double x;
    memcpy(&x, &b, sizeof x);
    return x;
}
static inline uint32_t ck_bitsf_(float x) {
    uint32_t b;
    memcpy(&b, &x, sizeof b);
    return b;
}
static inline float ck_from_bitsf_(uint32_t b) {
    float x;
    memcpy(&x, &b, sizeof x);
    return x;
}

static inline double ck_fabs(double x) { return __builtin_fabs(x); }
static inline float ck_fabsf(float x) { return __builtin_fabsf(x); }
static inline double ck_copysign(double x, double sign) { return __builtin_copysign(x, sign); }
static inline float ck_copysignf(float x, float sign) { return __builtin_copysignf(x, sign); }
#ifdef CK_X86_SIMD
static inline double ck_sqrt(double x) { return _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x))); }
static inline float ck_sqrtf(float x) { return _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x))); }
#else
static inline double ck_sqrt(double x) { return __builtin_sqrt(x); }
static inline float ck_sqrtf(float x) { return __builtin_sqrtf(x); }
#endif

/* The compiler puts these in place, with or without an instruction of their own */
static inline double ck_trunc(double x) { return __builtin_trunc(x); }
static inline double ck_floor(double x) { return __builtin_floor(x); }
static inline double ck_ceil(double x) { return __builtin_ceil(x); }
static inline double ck_rint(double x) { return __builtin_rint(x); } /* to the nearest; a half goes to the even one */
static inline float ck_truncf(float x) { return __builtin_truncf(x); }
static inline float ck_floorf(float x) { return __builtin_floorf(x); }
static inline float ck_ceilf(float x) { return __builtin_ceilf(x); }
static inline float ck_rintf(float x) { return __builtin_rintf(x); }
static inline double ck_nearbyint(double x) { return ck_rint(x); }
static inline float ck_nearbyintf(float x) { return ck_rintf(x); }

/* To the nearest; a half goes away from 0. The number just under a half keeps 0.49999999999999994 from becoming 1. */
static inline double ck_round(double x) { return ck_trunc(x + ck_copysign(0x1.fffffffffffffp-2, x)); }
static inline float ck_roundf(float x) { return ck_truncf(x + ck_copysignf(0x1.fffffep-2f, x)); }

/* The same as a whole number. 64 bits, where C's own has 32 on Windows. Too large, or not a number: INT64_MIN. */
#ifdef CK_X86_SIMD
static inline int64_t ck_lround(double x) { return _mm_cvttsd_si64(_mm_set_sd(x + ck_copysign(0x1.fffffffffffffp-2, x))); }
static inline int64_t ck_lroundf(float x) { return _mm_cvttss_si64(_mm_set_ss(x + ck_copysignf(0x1.fffffep-2f, x))); }
static inline int64_t ck_lrint(double x) { return _mm_cvtsd_si64(_mm_set_sd(x)); }
static inline int64_t ck_lrintf(float x) { return _mm_cvtss_si64(_mm_set_ss(x)); }

/* The smaller, the larger. When one of the two is not a number, the other one, as in C. */
static inline double ck_fmin(double a, double b) {
    __m128d x = _mm_set_sd(a), y = _mm_set_sd(b), bad = _mm_cmpunord_sd(y, y), m = _mm_min_sd(x, y);
    return _mm_cvtsd_f64(_mm_or_pd(_mm_and_pd(bad, x), _mm_andnot_pd(bad, m)));
}
static inline double ck_fmax(double a, double b) {
    __m128d x = _mm_set_sd(a), y = _mm_set_sd(b), bad = _mm_cmpunord_sd(y, y), m = _mm_max_sd(x, y);
    return _mm_cvtsd_f64(_mm_or_pd(_mm_and_pd(bad, x), _mm_andnot_pd(bad, m)));
}
static inline float ck_fminf(float a, float b) {
    __m128 x = _mm_set_ss(a), y = _mm_set_ss(b), bad = _mm_cmpunord_ss(y, y), m = _mm_min_ss(x, y);
    return _mm_cvtss_f32(_mm_or_ps(_mm_and_ps(bad, x), _mm_andnot_ps(bad, m)));
}
static inline float ck_fmaxf(float a, float b) {
    __m128 x = _mm_set_ss(a), y = _mm_set_ss(b), bad = _mm_cmpunord_ss(y, y), m = _mm_max_ss(x, y);
    return _mm_cvtss_f32(_mm_or_ps(_mm_and_ps(bad, x), _mm_andnot_ps(bad, m)));
}
#else
static inline int64_t ck_lround(double x) {
    double r = ck_round(x);
    return !(r >= -9223372036854775808.0 && r < 9223372036854775808.0) ? INT64_MIN : (int64_t)r;
}
static inline int64_t ck_lroundf(float x) {
    float r = ck_roundf(x);
    return !(r >= -9223372036854775808.0f && r < 9223372036854775808.0f) ? INT64_MIN : (int64_t)r;
}
static inline int64_t ck_lrint(double x) {
    double r = ck_rint(x);
    return !(r >= -9223372036854775808.0 && r < 9223372036854775808.0) ? INT64_MIN : (int64_t)r;
}
static inline int64_t ck_lrintf(float x) {
    float r = ck_rintf(x);
    return !(r >= -9223372036854775808.0f && r < 9223372036854775808.0f) ? INT64_MIN : (int64_t)r;
}
static inline double ck_fmin(double a, double b) { return __builtin_fmin(a, b); }
static inline double ck_fmax(double a, double b) { return __builtin_fmax(a, b); }
static inline float ck_fminf(float a, float b) { return __builtin_fminf(a, b); }
static inline float ck_fmaxf(float a, float b) { return __builtin_fmaxf(a, b); }
#endif
static inline double ck_fdim(double a, double b) { return a <= b ? 0 : a - b; } /* how much larger a is, or 0 */
static inline float ck_fdimf(float a, float b) { return a <= b ? 0 : a - b; }

/* x * 2^n */
static inline double ck_ldexp(double x, int n) {
    if (__builtin_expect(n < -1022 || n > 1023, 0)) return __builtin_ldexp(x, n);
    return x * ck_from_bits_((uint64_t)(n + 1023) << 52);
}
static inline float ck_ldexpf(float x, int n) {
    if (__builtin_expect(n < -126 || n > 127, 0)) return __builtin_ldexpf(x, n);
    return x * ck_from_bitsf_((uint32_t)(n + 127) << 23);
}
/* x = result * 2^*e, with the result from 0.5 to 1 */
static inline double ck_frexp(double x, int *e) {
    uint64_t b = ck_bits_(x);
    int p = (int)(b >> 52 & 0x7ff);
    if (__builtin_expect(p == 0 || p == 0x7ff, 0)) {
        *e = 0;
        return p ? x : __builtin_frexp(x, e);
    }
    *e = p - 1022;
    return ck_from_bits_((b & 0x800fffffffffffffu) | 0x3fe0000000000000u);
}
static inline float ck_frexpf(float x, int *e) { return (float)ck_frexp((double)x, e); }
/* The part after the point; *whole gets the rest. Both have the sign of x. */
static inline double ck_modf(double x, double *whole) {
    double t = ck_trunc(x);
    *whole = t;
    return ck_copysign(ck_fabs(x) == __builtin_inf() ? 0 : x - t, x);
}
static inline float ck_modff(float x, float *whole) {
    float t = ck_truncf(x);
    *whole = t;
    return ck_copysignf(ck_fabsf(x) == __builtin_inff() ? 0 : x - t, x);
}
/* The power of two in x: 3 for 8 up to 16 */
static inline int ck_ilogb(double x) {
    int p = (int)(ck_bits_(x) >> 52 & 0x7ff);
    return __builtin_expect(p == 0 || p == 0x7ff, 0) ? __builtin_ilogb(x) : p - 1023;
}
static inline int ck_ilogbf(float x) {
    int p = (int)(ck_bitsf_(x) >> 23 & 0xff);
    return __builtin_expect(p == 0 || p == 0xff, 0) ? __builtin_ilogbf(x) : p - 127;
}
static inline double ck_logb(double x) {
    int p = (int)(ck_bits_(x) >> 52 & 0x7ff);
    return __builtin_expect(p == 0 || p == 0x7ff, 0) ? __builtin_logb(x) : p - 1023;
}
static inline float ck_logbf(float x) {
    int p = (int)(ck_bitsf_(x) >> 23 & 0xff);
    return __builtin_expect(p == 0 || p == 0xff, 0) ? __builtin_logbf(x) : (float)(p - 127);
}
/* The next number a double can hold, from x towards y */
static inline double ck_nextafter(double x, double y) {
    if (__builtin_expect(x != x || y != y, 0)) return x + y;
    if (x == y) return y;
    if (x == 0) return ck_copysign(0x1p-1074, y);
    return ck_from_bits_(ck_bits_(x) + ((x < y) == (x > 0) ? 1 : UINT64_MAX));
}
static inline float ck_nextafterf(float x, float y) {
    if (__builtin_expect(x != x || y != y, 0)) return x + y;
    if (x == y) return y;
    if (x == 0) return ck_copysignf(0x1p-149f, y);
    return ck_from_bitsf_(ck_bitsf_(x) + ((x < y) == (x > 0) ? 1 : UINT32_MAX));
}

/* ==== What it lacks ==== */

/* ---- Between two values ---- */
#define CK_BETWEEN_(T, f)                                                                                                 \
    /* Within lo and hi */                                                                                                \
    static inline T ck_clamp##f(T x, T lo, T hi) { return x < lo ? lo : x > hi ? hi : x; }                                \
    static inline T ck_clamp01##f(T x) { return x < 0 ? 0 : x > 1 ? 1 : x; }                                              \
    /* From a (t = 0) to b (t = 1), exactly a and b at the ends. t may go past them. */                                   \
    static inline T ck_lerp##f(T a, T b, T t) { return t < (T)0.5 ? a + (b - a) * t : b - (b - a) * (1 - t); }            \
    /* The other way round: where x is between a (0) and b (1) */                                                         \
    static inline T ck_unlerp##f(T a, T b, T x) { return a == b ? 0 : (x - a) / (b - a); }                                \
    /* x from the range a..b to the range c..d */                                                                         \
    static inline T ck_remap##f(T x, T a, T b, T c, T d) { return ck_lerp##f(c, d, ck_unlerp##f(a, b, x)); }              \
    /* 0 at a, 1 at b, starting and ending gently. The second is gentler still. */                                        \
    static inline T ck_smoothstep##f(T a, T b, T x) {                                                                     \
        T t = ck_clamp01##f(ck_unlerp##f(a, b, x));                                                                       \
        return t * t * (3 - 2 * t);                                                                                       \
    }                                                                                                                     \
    static inline T ck_smootherstep##f(T a, T b, T x) {                                                                   \
        T t = ck_clamp01##f(ck_unlerp##f(a, b, x));                                                                       \
        return t * t * t * (t * (t * 6 - 15) + 10);                                                                       \
    }                                                                                                                     \
    /* x moved towards `to` by `step`, without going past it */                                                           \
    static inline T ck_approach##f(T x, T to, T step) {                                                                   \
        return x < to ? (to - x <= step ? to : x + step) : (x - to <= step ? to : x - step);                              \
    }                                                                                                                     \
    /* x moved towards `to`, quickly first and then ever slower: for smooth zooming and scrolling. Each `half` seconds    \
       it covers half of what is left, however many frames that takes. dt = seconds since the last frame. */              \
    static inline T ck_damp##f(T x, T to, T half, T dt) { return half <= 0 ? to : to + (x - to) * ck_exp2##f(-dt / half); } \
    /* x brought into lo <= x < hi by going round, like an angle or a repeating pattern: ck_wrap(-1, 0, 360) is 359 */    \
    static inline T ck_wrap##f(T x, T lo, T hi) {                                                                         \
        T w = hi - lo, r;                                                                                                 \
        if (!(w > 0)) return lo;                                                                                          \
        if (x >= lo && x < hi) return x;                                                                                  \
        r = ck_fmod##f(x - lo, w);                                                                                        \
        if (r < 0) r += w;                                                                                                \
        r += lo;                                                                                                          \
        return r < hi ? r : lo;                                                                                           \
    }                                                                                                                     \
    static inline T ck_rad##f(T degrees) { return degrees * (T)(CK_PI / 180); }                                           \
    static inline T ck_deg##f(T radians) { return radians * (T)(180 / CK_PI); }                                           \
    /* The short way round from angle a to angle b, from -pi to pi */                                                     \
    static inline T ck_angle##f(T a, T b) { return ck_remainder##f(b - a, (T)CK_TAU); }                                   \
    static inline T ck_lerp_angle##f(T a, T b, T t) { return a + ck_angle##f(a, b) * t; }                                 \
    static inline int ck_sign##f(T x) { return (x > 0) - (x < 0); }                                                       \
    /* The nearest multiple of step: ck_round_to(7.3, 0.5) is 7.5 */                                                      \
    static inline T ck_round_to##f(T x, T step) { return step == 0 ? x : ck_round##f(x / step) * step; }                  \
    /* Equal but for rounding: no further apart than `part` of the larger one, such as 1e-9. Near 0 nothing is near       \
       enough that way, so compare ck_fabs(a - b) with a number of your own there. */                                     \
    static inline bool ck_near##f(T a, T b, T part) {                                                                     \
        return a == b || ck_fabs##f(a - b) <= part * ck_fmax##f(ck_fabs##f(a), ck_fabs##f(b));                            \
    }
CK_BETWEEN_(double, )
CK_BETWEEN_(float, f)
#undef CK_BETWEEN_

/* ---- Chances ---- */
double ck_sigmoid(double x);  /* 1 / (1 + e^-x): any number to a chance from 0 to 1 */
double ck_logit(double p);    /* the other way round */
double ck_softplus(double x); /* log(1 + e^x), also for large x */
double ck_norm_cdf(double x); /* how much of a bell curve lies below x: 0.5 at 0, 0.975 at 1.96 */

/* ---- Whole numbers ---- */
static inline int64_t ck_imin(int64_t a, int64_t b) { return a < b ? a : b; }
static inline int64_t ck_imax(int64_t a, int64_t b) { return a > b ? a : b; }
static inline int64_t ck_iclamp(int64_t x, int64_t lo, int64_t hi) { return x < lo ? lo : x > hi ? hi : x; }
/* Division that rounds down, and what is left: ck_mod(-1, 7) is 6, where C's % gives -1. b is above 0. */
static inline int64_t ck_div(int64_t a, int64_t b) { return a / b - (a % b < 0); }
static inline int64_t ck_mod(int64_t a, int64_t b) {
    int64_t r = a % b;
    return r < 0 ? r + b : r;
}
/* Division that rounds up: how many boxes of b for a things. Both 0 or more, b above 0. */
static inline int64_t ck_div_up(int64_t a, int64_t b) { return a / b + (a % b != 0); }
static inline bool ck_is_pow2(uint64_t x) { return x && !(x & (x - 1)); }
static inline int ck_ilog2(uint64_t x) { return x ? 63 - __builtin_clzll(x) : -1; } /* the power of two in x */
/* The first power of two that is x or more. 0 when that needs more than 64 bits. */
static inline uint64_t ck_next_pow2(uint64_t x) {
    return x <= 1 ? 1 : x > (uint64_t)1 << 63 ? 0 : (uint64_t)1 << (64 - __builtin_clzll(x - 1));
}
uint64_t ck_gcd(uint64_t a, uint64_t b); /* the largest number that divides both */
uint64_t ck_isqrt(uint64_t x);           /* the square root, rounded down */
/* base^power into *out. False, and *out untouched, when it is too large for 64 bits. */
bool ck_ipow(int64_t base, unsigned power, int64_t *out);

/* A number to one byte of a color: rounded like ck_rint and kept within 0 to 255, also when it is infinite. What is not
   a number gives 0. For a color from 0 to 1, multiply by 255 first. */
#ifdef CK_X86_SIMD
static inline uint8_t ck_to_byte(double x) {
    return (uint8_t)_mm_cvtsd_si32(_mm_min_sd(_mm_max_sd(_mm_set_sd(x), _mm_setzero_pd()), _mm_set_sd(255)));
}
static inline uint8_t ck_to_bytef(float x) {
    return (uint8_t)_mm_cvtss_si32(_mm_min_ss(_mm_max_ss(_mm_set_ss(x), _mm_setzero_ps()), _mm_set_ss(255)));
}
#else
static inline uint8_t ck_to_byte(double x) {
    if (!(x > 0)) return 0;
    if (x >= 255) return 255;
    return (uint8_t)ck_rint(x);
}
static inline uint8_t ck_to_bytef(float x) {
    if (!(x > 0)) return 0;
    if (x >= 255) return 255;
    return (uint8_t)ck_rintf(x);
}
#endif
void ck_to_bytesf(const float *x, uint8_t *out, size_t n); /* the same for a whole row, several at once */

/* ---- Many numbers ---- The sum of none is 0. Their average, spread and middle is not a number. */
double ck_sum(const double *x, size_t n);   /* adds up what rounding loses too: a million times 0.1 is 100000 */
double ck_sumf(const float *x, size_t n);   /* as a double */
double ck_mean(const double *x, size_t n);  /* the average */
double ck_meanf(const float *x, size_t n);
double ck_stddev(const double *x, size_t n); /* how spread out: divides by n, as numpy does */
double ck_stddevf(const float *x, size_t n);
double ck_median(const double *x, size_t n); /* the middle one, or halfway between the two in the middle; leaves x as it is */
/* The number that percent of them are at most: 95 gives the time that 95 of 100 stay within, 0 the smallest, 100 the
   largest. Between two numbers it takes the part in between, as numpy does. Leaves x as it is. */
double ck_percentile(const double *x, size_t n, double percent);
/* How much y goes up and down with x: 1 always together, -1 always opposite, around 0 unrelated. ck_corr asks for a
   straight line (Pearson's); ck_rank_corr only that a larger x has a larger y (Spearman's, equal values share their
   rank). Not a number for fewer than 2 pairs, or when one side never changes. */
double ck_corr(const double *x, const double *y, size_t n);
double ck_rank_corr(const double *x, const double *y, size_t n);
double ck_dot(const double *a, const double *b, size_t n);
float ck_dotf(const float *a, const float *b, size_t n); /* the fast one for long vectors */
/* The smallest and the largest. Skips what is not a number; false when nothing is left. */
bool ck_range(const double *x, size_t n, double *lo, double *hi);
bool ck_rangef(const float *x, size_t n, float *lo, float *hi);

/* ---- Random numbers ----
       ck_rand r = ck_rand_seed(42);       the same seed always gives the same numbers
       int die = (int)ck_rand_below(&r, 6) + 1;
   One per thread. Not for passwords or keys. */
typedef struct ck_rand {
    uint64_t s[4];
} ck_rand;
ck_rand ck_rand_seed(uint64_t seed);
ck_rand ck_rand_any(void); /* different every time */
uint64_t ck_rand_next(ck_rand *r);
uint64_t ck_rand_below(ck_rand *r, uint64_t n); /* 0 to n - 1, all equally likely */
double ck_rand_01(ck_rand *r);                  /* 0 <= x < 1 */
double ck_rand_between(ck_rand *r, double lo, double hi);
double ck_rand_normal(ck_rand *r); /* a bell curve around 0, with a spread of 1 */
void ck_rand_shuffle(ck_rand *r, void *items, size_t n, size_t size);
void ck_rand_order(ck_rand *r, size_t *out, size_t n); /* the numbers 0 to n - 1 in a random order */
/* k different numbers from 0 to n - 1 into out, in a random order; all n of them if k is more. Returns how many. */
size_t ck_rand_some(ck_rand *r, size_t n, size_t k, size_t *out);

#endif
