/* ckmath.c - see ckmath.h.

   How most of it works: a table holds the answer for nearby numbers, and a short polynomial does the small step from
   there. Where one double is not exact enough, a number is kept as a sum of two: hi, and lo for what hi rounds off.
   No result may depend on the processor, so nothing here may be rounded differently with FMA instructions: the build
   turns off the compiler's own use of them (-ffp-contract=off), and two_prod gives the same two numbers either way. */
#ifndef _WIN32
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#endif
#include "ckmath.h"

#ifdef CK_X86_SIMD
#include <immintrin.h>
#endif
#include <stdlib.h>

#include "base.h"
#include "ckmath_tables.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define CK_HAVE_ARC4RANDOM 1
#elif defined(__linux__) && defined(__has_include)
#if __has_include(<sys/random.h>)
#include <sys/random.h>
#define CK_HAVE_GETRANDOM 1
#endif
#endif
#endif

#ifdef __FAST_MATH__
#error "ckmath.c can't be built with -ffast-math: it removes the steps that make the answers exact"
#endif

#define INF __builtin_inf()
#define NOT_A_NUMBER __builtin_nan("")
#define INF_F __builtin_inff()
#define NOT_A_NUMBER_F __builtin_nanf("")
/* Always merged into the function that calls it: a call in between costs as much as the work itself */
#define FAST static inline __attribute__((always_inline))
#define RARE(x) __builtin_expect(!!(x), 0)
/* x rounded to 26 digits. Both that and what is left of x then have so few digits that their products are exact. Cutting
   digits off instead of rounding would leave one too many. */
#define HALF(x) ck_from_bits_((ck_bits_(x) + 0x4000000u) & 0xfffffffff8000000u)
typedef unsigned __int128 u128;
typedef struct {
    double hi, lo;
} dd;

/* x rounded to a whole number, for |x| < 2^51, also as a double. Added to such a large number, what comes after the
   point falls off: faster than converting there and back. */
FAST int64_t nearest(double x, double *n) {
    const double large = 0x1.8p52;
    double y = x + large;
    *n = y - large;
    return (int64_t)(ck_bits_(y) - ck_bits_(large));
}
FAST double at(double x, int64_t e) { return ck_from_bits_(ck_bits_(x) + ((uint64_t)e << 52)); } /* x * 2^e */

/* a*b = result + *err, exactly */
FAST double two_prod(double a, double b, double *err) {
    double p = a * b;
#ifdef __FMA__
    *err = __builtin_fma(a, b, -p);
#else
    double ah = HALF(a), al = a - ah, bh = HALF(b), bl = b - bh;
    *err = al * bl - (((p - ah * bh) - al * bh) - ah * bl);
#endif
    return p;
}
/* a + b = hi + lo, exactly, for |a| >= |b| or a == 0 */
FAST dd fast_sum(double a, double b) {
    double s = a + b;
    return (dd){s, (a - s) + b};
}
FAST dd two_sum(double a, double b) {
    double s = a + b, t = s - a;
    return (dd){s, (a - (s - t)) + (b - t)};
}
/* sqrt(x + more), with `more` far smaller. hi has 26 digits: its square is exact, so x - hi*hi is what is missing. */
FAST dd root(double x, double more) {
    double s = ck_sqrt(x), h = HALF(s);
    return (dd){h, ((x - h * h) + more) / (s + h)};
}
/* c[0] + c[1]*x + ..., taking the terms in pairs: more work, but less of it has to wait */
FAST double poly2(const double *c, int n, double x) {
    double y = x * x;
    int i = (n - 1) & ~1;
    double r = i + 1 < n ? c[i] + c[i + 1] * x : c[i];
    for (i -= 2; i >= 0; i -= 2) r = r * y + (c[i] + c[i + 1] * x);
    return r;
}
FAST double poly4(const double *c, int n, double x) {
    double y = x * x, z = y * y;
    int i = (n - 1) & ~3;
    double r = poly2(c + i, n - i, x);
    for (i -= 4; i >= 0; i -= 4) r = r * z + ((c[i] + c[i + 1] * x) + y * (c[i + 2] + c[i + 3] * x));
    return r;
}

/* ---- exp ---- */

/* 2^e * hi * (1 + p) */
typedef struct {
    double hi, p;
    int64_t e;
} power;

FAST power power_of(int64_t k, double r) { /* 2^(k/128) * e^r, |r| < 0.0028 */
    const double *t = EXP_T[k & 127];
    double r2 = r * r;
    return (power){t[0], t[1] + (r + r2 * ((0.5 + r * 0x1.5555555555555p-3) + r2 * (0x1.5555555555555p-5 + r * 0x1.1111111111111p-7))), k >> 7};
}
FAST power power_e(double x, double lo) { /* e^(x + lo) */
    double n;
    int64_t k = nearest(x * E_INV, &n);
    return power_of(k, (x - n * E_STEP_HI) - n * E_STEP_LO + lo);
}

/* (s + err) * 2^e, where that may be too large, or so small that fewer digits fit. s is near 1. */
static __attribute__((noinline)) double shift_far(double s, double err, int64_t e) {
    if (e > 1030) return ck_copysign(INF, s);
    if (e > 1000) return (s + err) * 0x1p1000 * at(1, e - 1000);
    if (e > -1000) return (s + err) * at(1, e);
    if (e < -1100) return ck_copysign(0, s);
    double up = at(1, e + 1022), y = s * up, lo = err * up, sum = y + lo; /* 2^1022 times too large */
    if (ck_fabs(sum) < 1) {                                              /* round once, where the last digit will be */
        double one = ck_copysign(1, sum), hi = one + sum;
        lo += y - sum;
        lo = one - hi + sum + lo;
        sum = ck_copysign((hi + lo) - one, s);
    }
    return sum * 0x1p-1022;
}
FAST double power_value(power w) {
    if (RARE(w.e < -960 || w.e > 1022)) /* from there on s * w.p would lose digits */
        return shift_far(w.hi, w.hi * w.p, w.e);
    double s = at(w.hi, w.e);
    return s + s * w.p;
}

double ck_exp(double x) {
    if (RARE(!(ck_fabs(x) < 750))) return x != x ? x : x > 0 ? INF : 0;
    return power_value(power_e(x, 0));
}
double ck_exp2(double x) {
    if (RARE(!(ck_fabs(x) < 1100))) return x != x ? x : x > 0 ? INF : 0;
    double n;
    int64_t k = nearest(x * 128, &n);
    return power_value(power_of(k, (x - n * 0x1p-7) * LN2));
}
double ck_exp10(double x) {
    if (RARE(!(ck_fabs(x) < 350))) return x != x ? x : x > 0 ? INF : 0;
    double n;
    int64_t k = nearest(x * TEN_INV, &n);
    return power_value(power_of(k, ((x - n * TEN_STEP_HI) - n * TEN_STEP_LO) * LN10));
}
double ck_expm1(double x) {
    if (RARE(!(ck_fabs(x) < 700))) return x != x ? x : x > 0 ? ck_exp(x) : -1;
    static const double P[7] = {0.5, 0x1.5555555555555p-3, 0x1.5555555555555p-5, 0x1.1111111111111p-7, 0x1.6c16c16c16c17p-10, 0x1.a01a01a01a01ap-13, 0x1.a01a01a01a01ap-16};
    if (ck_fabs(x) < 0x1p-5) return RARE(ck_fabs(x) < 0x1p-54) ? x : x + x * x * poly2(P, 7, x);
    power w = power_e(x, 0);
    if (RARE(w.e > 60)) return power_value(w);
    double s = at(w.hi, w.e);
    dd a = two_sum(s, -1);
    return a.hi + (a.lo + s * w.p);
}

/* Floats are worked out in double, with fewer terms: the result is the nearest float in all but rare cases. */
FAST double exp_f(double x) { /* |x| < 700 */
    double n;
    int64_t k = nearest(x * E_INV, &n);
    double r = x - n * (E_STEP_HI + E_STEP_LO), r2 = r * r, s = at(EXP_T[k & 127][0], k >> 7);
    return s + s * (r + r2 * (0.5 + r * 0x1.5555555555555p-3));
}
float ck_expf(float x) {
    if (RARE(!(ck_fabsf(x) < 110))) return x != x ? x : x > 0 ? INF_F : 0;
    return (float)exp_f((double)x);
}
float ck_exp2f(float x) {
    if (RARE(!(ck_fabsf(x) < 160))) return x != x ? x : x > 0 ? INF_F : 0;
    return (float)exp_f((double)x * LN2);
}
float ck_exp10f(float x) {
    if (RARE(!(ck_fabsf(x) < 50))) return x != x ? x : x > 0 ? INF_F : 0;
    return (float)exp_f((double)x * LN10);
}
float ck_expm1f(float x) {
    if (RARE(!(ck_fabsf(x) < 110))) return x != x ? x : x > 0 ? INF_F : -1;
    static const double P[5] = {0.5, 0x1.5555555555555p-3, 0x1.5555555555555p-5, 0x1.1111111111111p-7, 0x1.6c16c16c16c17p-10};
    double y = (double)x;
    if (ck_fabsf(x) < 0.0625f) return x == 0 ? x : (float)(y + y * y * poly2(P, 5, y));
    return (float)(exp_f(y) - 1);
}

/* ---- log ---- */

#define LOG_FROM 0x3fe6000000000000u /* 0.6875 */

/* x = 2^n * z with z from 0.6875 to 1.375, and z * inv = 1 + r + lost. No digit is lost: inv and the first part of z
   have few digits. */
typedef struct {
    double n, r, lost, inv;
    int i;
} near_one;

FAST near_one split_log(uint64_t b, double more) { /* b = the bits of x. `more` is added to z; it is less than the last digit of it. */
    uint64_t t = b - LOG_FROM;
    near_one s;
    s.i = (int)(t >> 45 & 127);
    s.n = (double)(int32_t)((int64_t)t >> 52);
    uint64_t iz = b - (t & 0xfff0000000000000u);
    double z = ck_from_bits_(iz), zh = ck_from_bits_((iz + 0x20000000u) & 0xffffffffc0000000u);
    s.inv = LN_T[s.i][0];
    double rh = zh * s.inv - 1, rl = ((z - zh) + more) * s.inv;
    s.r = rh + rl;
    s.lost = (rh - s.r) + rl;
    return s;
}
FAST double down(uint64_t b) { /* 2^-n for that n, for numbers from 2^-1000 to 2^1000 */
    return ck_from_bits_((uint64_t)(1023 - ((int64_t)(b - LOG_FROM) >> 52)) << 52);
}
/* log(1 + r) - r */
FAST double log_tail(double r) {
    double r2 = r * r;
    return r2 * ((-0.5 + r * 0x1.5555555555555p-2) + r2 * ((-0.25 + r * 0x1.999999999999ap-3) + r2 * ((-0x1.5555555555555p-3 + r * 0x1.2492492492492p-3) - r2 * 0.125)));
}
/* 0, too small to be stored in full, below 0, infinite or not a number. True when *out is the
   logarithm, otherwise *b gets the bits to go on with. */
static __attribute__((noinline)) bool log_rare(double x, uint64_t *b, double *out) {
    if (x == 0) *out = -INF;
    else if (x < 0) *out = NOT_A_NUMBER;
    else if (x != x || x == INF) *out = x;
    else return *b = ck_bits_(x * 0x1p52) - ((uint64_t)52 << 52), false;
    return true;
}
#define LOG_START(x)                                                                    \
    uint64_t b = ck_bits_(x);                                                           \
    if (RARE(b - 0x0010000000000000u >= 0x7ff0000000000000u - 0x0010000000000000u)) {   \
        double out = 0;                                                                 \
        if (log_rare(x, &b, &out)) return out;                                          \
    }

FAST double ln_end(near_one s) {
    const double *t = LN_T[s.i];
    dd w = fast_sum(s.n * LN_K_HI + t[1], s.r);
    return w.hi + (w.lo + s.lost + (s.n * LN_K_LO + t[2]) + log_tail(s.r));
}
FAST double ln_of(dd x) {
    uint64_t b = ck_bits_(x.hi);
    return ln_end(split_log(b, x.lo * down(b)));
}
double ck_ln(double x) {
    LOG_START(x)
    return ln_end(split_log(b, 0));
}
FAST double log_other(uint64_t b, const double (*table)[3], double k_hi, double k_lo, double m_hi, double m_lo) {
    near_one s = split_log(b, 0);
    const double *t = table[s.i];
    double h = HALF(s.r), l = (s.r - h) + s.lost;
    dd w = fast_sum(s.n * k_hi + t[1], h * m_hi); /* both exact */
    return w.hi + (w.lo + (s.n * k_lo + t[2] + (h * m_lo + (l + log_tail(s.r)) * (m_hi + m_lo))));
}
double ck_log2(double x) {
    LOG_START(x)
    return log_other(b, LOG2_T, LOG2_K_HI, LOG2_K_LO, LOG2_M_HI, LOG2_M_LO);
}
double ck_log10(double x) {
    LOG_START(x)
    return log_other(b, LOG10_T, LOG10_K_HI, LOG10_K_LO, LOG10_M_HI, LOG10_M_LO);
}
double ck_log1p(double x) {
    if (RARE(!(x > -1 && x < 0x1p60))) return x == -1 ? -INF : x < -1 ? NOT_A_NUMBER : ck_ln(x);
    if (RARE(ck_fabs(x) < 0x1p-54)) return x;
    return ln_of(two_sum(1, x));
}

/* log(x + more * 2^n) in two parts, off by 2^-65 or so; b = the bits of x */
FAST dd log_dd(uint64_t b, double more) {
    near_one s = split_log(b, more);
    const double *t = LN_T[s.i];
    double r = s.r, rh = HALF(r), rl = (r - rh) + s.lost;
    dd w = fast_sum(s.n * LN_K_HI + t[1], rh), h = fast_sum(w.hi, -0.5 * rh * rh); /* all exact */
    double r2 = r * r;
    double rest = r * r2 * ((0x1.5555555555555p-2 - r * 0.25) + r2 * ((0x1.999999999999ap-3 - r * 0x1.5555555555555p-3) + r2 * ((0x1.2492492492492p-3 - r * 0.125) + r2 * 0x1.c71c71c71c71cp-4)));
    return (dd){h.hi, (w.lo + h.lo) + (s.n * LN_K_LO + t[2]) + (rl + (rest - 0.5 * rl * (rh + r)))};
}
FAST dd log_of(dd x) {
    uint64_t b = ck_bits_(x.hi);
    return log_dd(b, x.lo * down(b));
}

FAST double log_f(double x) { /* every float above 0 is a full double */
    uint64_t b = ck_bits_(x), t = b - LOG_FROM;
    const double *l = LN_T[t >> 45 & 127];
    double z = ck_from_bits_(b - (t & 0xfff0000000000000u)), r = z * l[0] - 1, r2 = r * r;
    return ((double)(int32_t)((int64_t)t >> 52) * LN2 + l[1]) + (r + r2 * ((-0.5 + r * 0x1.5555555555555p-2) + r2 * (-0.25 + r * 0x1.999999999999ap-3)));
}
#define LOGF_START(x) \
    if (RARE(!(x > 0 && x < INF_F))) return x == 0 ? -INF_F : x < 0 ? NOT_A_NUMBER_F : x;
float ck_lnf(float x) {
    LOGF_START(x)
    return (float)log_f((double)x);
}
float ck_log2f(float x) {
    LOGF_START(x)
    return (float)(log_f((double)x) * (LOG2_M_HI + LOG2_M_LO));
}
float ck_log10f(float x) {
    LOGF_START(x)
    return (float)(log_f((double)x) * (LOG10_M_HI + LOG10_M_LO));
}
float ck_log1pf(float x) {
    if (RARE(!(x > -1 && x < INF_F))) return x == -1 ? -INF_F : x < -1 ? NOT_A_NUMBER_F : x;
    double y = (double)x;
    if (ck_fabsf(x) < 0x1p-7f) return x == 0 ? x : (float)(y + log_tail(y));
    return (float)log_f(1 + y);
}

/* ---- pow ---- */

static int whole_kind(double y) { /* 0: not whole, 1: odd, 2: even */
    double a = ck_fabs(y);
    if (a >= 0x1p53) return 2;
    if (ck_trunc(a) != a) return 0;
    return (int64_t)a & 1 ? 1 : 2;
}
static __attribute__((noinline)) double pow_rare(double x, double y) {
    if (y == 0 || x == 1) return 1;
    if (x != x || y != y) return x + y;
    double a = ck_fabs(x);
    if (ck_fabs(y) == INF) return a == 1 ? 1 : (a > 1) == (y > 0) ? INF : 0;
    int kind = whole_kind(y);
    if (a == 0 || a == INF) return ck_copysign((a == 0) == (y < 0) ? INF : 0, kind == 1 ? x : 1);
    if (x < 0 && !kind) return NOT_A_NUMBER;
    double sign = x < 0 && kind == 1 ? -1 : 1;
    if (a == 1) return sign;
    if (ck_fabs(y) > 0x1p70) return sign * ((a > 1) == (y > 0) ? INF : 0);
    if (ck_fabs(y) < 0x1p-70) return 1;
    uint64_t b = ck_bits_(a);
    if (b >> 52 == 0) b = ck_bits_(a * 0x1p52) - ((uint64_t)52 << 52);
    dd l = log_dd(b, 0);
    double e, h = two_prod(l.hi, y, &e);
    if (h > 720) return sign * INF;
    if (h < -760) return sign * 0;
    return sign * power_value(power_e(h, e + l.lo * y));
}
double ck_pow(double x, double y) {
    uint64_t b = ck_bits_(x), c = ck_bits_(y) & 0x7fffffffffffffffu;
    /* x above 0 and stored in full, y from 2^-64 to 2^64 */
    if (RARE(b - 0x0010000000000000u >= 0x7fe0000000000000u || c - 0x3bf0000000000000u >= 0x0800000000000000u)) return pow_rare(x, y);
    dd l = log_dd(b, 0);
    double e, h = two_prod(l.hi, y, &e);
    if (RARE(!(ck_fabs(h) < 700))) return pow_rare(x, y);
    return power_value(power_e(h, e + l.lo * y));
}
float ck_powf(float x, float y) {
    if (RARE(!(x > 0 && x < INF_F && ck_fabsf(y) < 0x1p30f))) return (float)pow_rare((double)x, (double)y);
    uint64_t b = ck_bits_((double)x), t = b - LOG_FROM;
    const double *l = LN_T[t >> 45 & 127];
    double z = ck_from_bits_(b - (t & 0xfff0000000000000u)), r = z * l[0] - 1; /* exact */
    double h = (double)y * (((double)(int32_t)((int64_t)t >> 52) * LN2 + l[1]) + (r + log_tail(r)));
    if (RARE(!(ck_fabs(h) < 110))) return h > 0 ? INF_F : 0;
    return (float)exp_f(h);
}

/* ---- Roots ---- */

/* 1 / cbrt(a): the exponent divided by -3 is right to 4 bits, and each step makes it 3 or 4 times as many */
FAST double inverse_cbrt(double a) {
    double y = ck_from_bits_(0x553ef0ff00000000u - ((ck_bits_(a) >> 32) * 0xaaaaaaabu >> 33 << 32));
    double e = 1 - a * y * y * y;
    y += y * e * (0x1.5555555555555p-2 + e * (0x1.c71c71c71c71cp-3 + e * 0x1.61f9add3c0ca4p-3));
    e = 1 - a * y * y * y;
    return y + y * e * (0x1.5555555555555p-2 + e * 0x1.c71c71c71c71cp-3);
}
double ck_cbrt(double x) {
    double a = ck_fabs(x), back = 1;
    if (RARE(!(a > 0x1p-600 && a < 0x1p600))) {
        if (a == 0 || a == INF || x != x) return x;
        if (a < 1) a *= 0x1p600, back = 0x1p-200;
        else a *= 0x1p-600, back = 0x1p200;
    }
    double y = inverse_cbrt(a), t = HALF(a * y * y), tt = t * t, err, ttt = two_prod(tt, t, &err); /* tt is exact */
    double q = ((a - ttt) - err) * y * y * y; /* t*t*t = a * (1 - q) */
    return ck_copysign((t + t * q * (0x1.5555555555555p-2 + q * 0x1.c71c71c71c71cp-3)) * back, x);
}
float ck_cbrtf(float x) {
    double a = (double)ck_fabsf(x);
    if (RARE(!(a > 0 && a < INF))) return x;
    double y = inverse_cbrt(a);
    return ck_copysignf((float)(a * y * y), x);
}
double ck_hypot(double x, double y) {
    double a = ck_fabs(x), b = ck_fabs(y), back = 1;
    if (RARE(!(a < 0x1p500 && b < 0x1p500 && a + b > 0x1p-450))) {
        if (a == INF || b == INF) return INF;
        if (a != a || b != b || a + b == 0) return a + b;
        double s = a > 0x1p400 || b > 0x1p400 ? 0x1p-600 : 0x1p600;
        a *= s, b *= s, back = 1 / s;
    }
    return ck_sqrt(a * a + b * b) * back;
}
float ck_hypotf(float x, float y) {
    double a = (double)x, b = (double)y;
    if (RARE(ck_fabs(a) == INF || ck_fabs(b) == INF)) return INF_F;
    return (float)ck_sqrt(a * a + b * b);
}

/* ---- sin, cos, tan ---- */

/* Any size of x, however close to a multiple of pi/2: x * 2/pi with whole numbers, keeping only the bits that matter */
static __attribute__((noinline)) int64_t quarter_far(double x, dd *r) {
    uint64_t b = ck_bits_(x), m = (b & 0xfffffffffffffu) | 0x10000000000000u;
    int e = (int)(b >> 52 & 0x7ff) - 1075, from = 126 + e; /* the bits before this one are whole turns */
    uint64_t w[3];
    for (int i = 0; i < 3; i++) {
        int j = from / 64 + i, s = from % 64;
        w[i] = s ? TWO_OVER_PI[j] << s | TWO_OVER_PI[j + 1] >> (64 - s) : TWO_OVER_PI[j];
    }
    u128 v = (u128)m * w[1] + (uint64_t)(((u128)m * w[2]) >> 64);
    v += (u128)(m * w[0]) << 64; /* 2 bits before the point, 126 after */
    int64_t k = (int64_t)(((uint64_t)(v >> 64) + 0x2000000000000000u) >> 62);
    v -= (u128)(uint64_t)k << 126;
    bool neg = v >> 127;
    if (neg) v = -v;
    int lead = v >> 64 ? __builtin_clzll((uint64_t)(v >> 64)) : 64 + __builtin_clzll((uint64_t)v | 1);
    v <<= lead;
    double unit = ck_from_bits_((uint64_t)(1023 - 126 - lead + 64) << 52);
    uint64_t hi = (uint64_t)(v >> 64);
    double fh = (double)(int64_t)(hi >> 11) * 0x1p11 * unit;
    double fl = ((double)(int64_t)(hi & 0x7ff) + (double)(uint32_t)(v >> 32) * 0x1p-32) * unit;
    double err, h = two_prod(fh, PIO2_HI, &err);
    dd s = fast_sum(h, err + (fh * PIO2_LO + fl * PIO2_HI));
    if (neg != (x < 0)) s.hi = -s.hi, s.lo = -s.lo;
    *r = s;
    return x < 0 ? -k : k;
}
/* x = k * pi/2 + r, |r| up to pi/4 */
FAST int64_t quarter(double x, dd *r) {
    double n;
    int64_t k = nearest(x * PIO2_INV, &n);
    /* The first product is exact for |n| < 2^20. fast_sum is right though t may be the smaller one: t is a multiple of
       2^-53, and the last digit of w is below that. */
    dd h = fast_sum(x - n * PIO2_1, -(n * (PIO2_2 + PIO2_3)));
    if (RARE(!(ck_fabs(x) < 1e6 && ck_fabs(h.hi) > 0x1p-7))) { /* close to a multiple, too few digits are left */
        if (ck_fabs(x) < 0.7) h = (dd){x, 0};
        else {
            dd far_one; /* one of its own: h can then stay out of memory */
            k = quarter_far(x, &far_one);
            h = far_one;
        }
    }
    *r = h;
    return k;
}
typedef struct {
    double s, c, s_lo, c_lo;
} both;

/* sin and cos of r, up to pi/4. Both at once takes no longer than one, and saves a jump that would be guessed wrong
   half of the time. */
FAST both sin_cos(dd r) {
    double z = r.hi * r.hi;
#ifdef CK_X86_SIMD
    __m128d zz = _mm_set1_pd(z), z2 = _mm_set1_pd(z * z), z4 = _mm_mul_pd(z2, z2);
#define C(i) _mm_load_pd(SIN_COS_P[i])
#define PAIR(i) _mm_add_pd(C(i), _mm_mul_pd(zz, C((i) + 1)))
    __m128d p = _mm_add_pd(_mm_add_pd(PAIR(0), _mm_mul_pd(z2, PAIR(2))), _mm_mul_pd(z4, _mm_add_pd(PAIR(4), _mm_mul_pd(z2, C(6)))));
#undef PAIR
#undef C
    double ps = _mm_cvtsd_f64(p), pc = _mm_cvtsd_f64(_mm_unpackhi_pd(p, p));
#else
    double z2 = z * z, z4 = z2 * z2;
#define S_PAIR(i, k) (SIN_COS_P[i][k] + z * SIN_COS_P[(i) + 1][k])
    double ps = (S_PAIR(0, 0) + z2 * S_PAIR(2, 0)) + z4 * (S_PAIR(4, 0) + z2 * SIN_COS_P[6][0]);
    double pc = (S_PAIR(0, 1) + z2 * S_PAIR(2, 1)) + z4 * (S_PAIR(4, 1) + z2 * SIN_COS_P[6][1]);
#undef S_PAIR
#endif
    double half = 0.5 * z, w = 1 - half;
    return (both){r.hi, w, r.hi * z * ps + r.lo * w, ((1 - w) - half) + (z * z * pc - r.hi * r.lo)};
}
FAST double turned(double s, double c, int64_t k) { /* sin(r + k * pi/2) */
    uint64_t odd = (uint64_t)-(k & 1);
    return ck_from_bits_(((ck_bits_(s) & ~odd) | (ck_bits_(c) & odd)) ^ (uint64_t)(k & 2) << 62);
}
double ck_sin(double x) {
    if (RARE(!(ck_fabs(x) < INF))) return NOT_A_NUMBER;
    if (RARE(ck_fabs(x) < 0x1p-27)) return x; /* also keeps -0 */
    dd r;
    int64_t k = quarter(x, &r);
    both v = sin_cos(r);
    return turned(v.s + v.s_lo, v.c + v.c_lo, k);
}
double ck_cos(double x) {
    if (RARE(!(ck_fabs(x) < INF))) return NOT_A_NUMBER;
    dd r;
    int64_t k = quarter(x, &r);
    both v = sin_cos(r);
    return turned(v.s + v.s_lo, v.c + v.c_lo, k + 1);
}
void ck_sincos(double x, double *s, double *c) {
    if (RARE(!(ck_fabs(x) < INF && ck_fabs(x) >= 0x1p-27))) {
        *s = ck_sin(x), *c = ck_cos(x);
        return;
    }
    dd r;
    int64_t k = quarter(x, &r);
    both v = sin_cos(r);
    double a = v.s + v.s_lo, b = v.c + v.c_lo;
    *s = turned(a, b, k), *c = turned(a, b, k + 1);
}
double ck_tan(double x) {
    if (RARE(!(ck_fabs(x) < INF))) return NOT_A_NUMBER;
    if (RARE(ck_fabs(x) < 0x1p-27)) return x;
    dd r;
    int64_t k = quarter(x, &r);
    both v = sin_cos(r);
    dd s = fast_sum(v.s, v.s_lo), c = fast_sum(v.c, v.c_lo), top = k & 1 ? c : s, bottom = k & 1 ? (dd){-s.hi, -s.lo} : c;
    double inv = 1 / bottom.hi, q = top.hi * inv, err, p = two_prod(q, bottom.hi, &err);
    return q + (((top.hi - p) - err) + (top.lo - q * bottom.lo)) * inv;
}
FAST int64_t quarter_pi(double x, dd *r) { /* |x| up to 2^40 */
    double n;
    int64_t k = nearest(x + x, &n);
    double f = x - n * 0.5, err, h = two_prod(f, PI_HI, &err); /* f is exact */
    *r = fast_sum(h, err + f * PI_LO);
    return k;
}
double ck_sinpi(double x) {
    if (RARE(!(ck_fabs(x) < INF))) return NOT_A_NUMBER;
    if (RARE(ck_trunc(x) == x)) return ck_copysign(0, x);
    if (RARE(ck_fabs(x) < 0x1p-400)) return x * PI_HI;
    if (RARE(ck_fabs(x) > 0x1p40)) x -= 2 * ck_rint(x * 0.5);
    dd r;
    int64_t k = quarter_pi(x, &r);
    both v = sin_cos(r);
    return turned(v.s + v.s_lo, v.c + v.c_lo, k);
}
double ck_cospi(double x) {
    if (RARE(!(ck_fabs(x) < INF))) return NOT_A_NUMBER;
    x = ck_fabs(x);
    if (RARE(x >= 0x1p52)) return x < 0x1p53 && (int64_t)x & 1 ? -1 : 1;
    if (RARE(x < 0x1p-400)) return 1;
    if (RARE(x > 0x1p40)) x -= 2 * ck_rint(x * 0.5);
    dd r;
    int64_t k = quarter_pi(x, &r);
    if (RARE(r.hi == 0)) return k & 1 ? 0 : k & 2 ? -1 : 1;
    both v = sin_cos(r);
    return turned(v.s + v.s_lo, v.c + v.c_lo, k + 1);
}

FAST int64_t quarter_f(double x, double *r) {
    if (RARE(!(ck_fabs(x) < 1e6))) {
        dd d;
        int64_t k = quarter_far(x, &d);
        *r = d.hi;
        return k;
    }
    double n;
    int64_t k = nearest(x * PIO2_INV, &n);
    *r = (x - n * PIO2_1) - n * (PIO2_2 + PIO2_3);
    return k;
}
FAST both sin_cos_f(double r) {
    double z = r * r, z2 = z * z;
    return (both){.s = r + r * z * ((SINF_P[0] + z * SINF_P[1]) + z2 * (SINF_P[2] + z * SINF_P[3])),
                  .c = 1 - 0.5 * z + z2 * ((COSF_P[0] + z * COSF_P[1]) + z2 * (COSF_P[2] + z * COSF_P[3]))};
}
float ck_sinf(float x) {
    if (RARE(!(ck_fabsf(x) < INF_F))) return NOT_A_NUMBER_F;
    if (RARE(x == 0)) return x;
    double r;
    int64_t k = quarter_f((double)x, &r);
    both v = sin_cos_f(r);
    return (float)turned(v.s, v.c, k);
}
float ck_cosf(float x) {
    if (RARE(!(ck_fabsf(x) < INF_F))) return NOT_A_NUMBER_F;
    double r;
    int64_t k = quarter_f((double)x, &r);
    both v = sin_cos_f(r);
    return (float)turned(v.s, v.c, k + 1);
}
void ck_sincosf(float x, float *s, float *c) {
    if (RARE(!(ck_fabsf(x) < INF_F) || x == 0)) {
        *s = ck_sinf(x), *c = ck_cosf(x);
        return;
    }
    double r;
    int64_t k = quarter_f((double)x, &r);
    both v = sin_cos_f(r);
    *s = (float)turned(v.s, v.c, k), *c = (float)turned(v.s, v.c, k + 1);
}
float ck_tanf(float x) {
    if (RARE(!(ck_fabsf(x) < INF_F))) return NOT_A_NUMBER_F;
    if (RARE(x == 0)) return x;
    double r;
    int64_t k = quarter_f((double)x, &r);
    both v = sin_cos_f(r);
    return (float)(turned(v.s, v.c, k) / turned(v.s, v.c, k + 1));
}
float ck_sinpif(float x) { return (float)ck_sinpi((double)x); }
float ck_cospif(float x) { return (float)ck_cospi((double)x); }

/* ---- asin, acos, atan ---- */

/* The row of ATAN_T for an angle whose tangent is about q: one for everything below 1/16, then 8 for each doubling, and
   one from 64 on */
FAST const double *atan_row(float q) {
#ifdef CK_X86_SIMD
    float f = _mm_cvtss_f32(_mm_min_ss(_mm_max_ss(_mm_set_ss(q), _mm_set_ss(0x1.fp-5f)), _mm_set_ss(64)));
#else
    float f = q < 0x1.fp-5f ? 0x1.fp-5f : q > 64.0f ? 64.0f : q;
#endif
    return ATAN_T[(ck_bitsf_(f) >> 20) - (ck_bitsf_(0x1.fp-5f) >> 20)];
}
double ck_atan(double x) {
    double a = ck_fabs(x);
    if (RARE(!(a < 0x1p60 && a > 0x1p-27))) return x != x || a <= 0x1p-27 ? x : ck_copysign(PIO2_HI, x);
    /* atan(a) = atan(c) + atan((a - c) / (1 + c*a)). In the last row c is infinite: there it is atan(-1 / a). */
    const double *w = atan_row((float)a);
    double t = (a * w[1] - w[0]) / (w[1] + w[0] * a), z = t * t;
    dd r = fast_sum(w[2], t);
    return ck_copysign(r.hi + (r.lo + (w[3] + t * z * poly2(ATAN_P, 6, z))), x);
}
double ck_atan2(double y, double x) {
    double a = ck_fabs(y), b = ck_fabs(x);
    if (RARE(!(a > 0x1p-100 && a < 0x1p100 && b > 0x1p-100 && b < 0x1p100))) {
        if (x != x || y != y) return x + y;
        bool left = ck_bits_(x) >> 63;
        if (a == 0) return ck_copysign(left ? PI_HI : 0, y);
        if (b == 0) return ck_copysign(PIO2_HI, y);
        if (a == INF) return ck_copysign(b < INF ? PIO2_HI : left ? 3 * (PIO2_HI / 2) : PIO2_HI / 2, y);
        if (b == INF) return ck_copysign(left ? PI_HI : 0, y);
        int ea, eb;
        a = ck_frexp(a, &ea), b = ck_frexp(b, &eb);
        if (ea - eb > 70) return ck_copysign(PIO2_HI, y);
        if (ea - eb < -70) return ck_copysign(left ? PI_HI : ck_ldexp(a / b, ea - eb), y);
        a = ck_ldexp(a, ea - eb);
    }
    /* As in ck_atan, with a/b for a. c has so few digits that the top is exact but for one rounding. `missing` is what the
       division rounded off. Left of 0 the angle is taken from pi, without a jump. */
    const double *w = atan_row((float)a / (float)b);
    static const double SIDE[2][3] = {{0, 0, 1}, {PI_HI, PI_LO, -1}};
    const double *side = SIDE[x < 0];
    double bh = HALF(b), top = (a * w[1] - w[0] * bh) - w[0] * (b - bh), under = b * w[1] + w[0] * a;
    double inv = 1 / under, t = top * inv, err, p = two_prod(t, under, &err), z = t * t, missing = ((top - p) - err) * inv;
    dd s = fast_sum(side[0], side[2] * w[2]), r = fast_sum(s.hi, side[2] * t);
    return ck_copysign(r.hi + (r.lo + (s.lo + (side[1] + side[2] * (w[3] + (t * z * poly2(ATAN_P, 6, z) + missing))))), y);
}
FAST double atan_f(double t) { /* |t| <= 1 */
    double z = t * t;
    return t + t * z * poly4(ATANF_P, 12, z);
}
float ck_atanf(float x) {
    double y = (double)x;
    if (ck_fabsf(x) <= 1) return x == 0 ? x : (float)atan_f(y);
    if (RARE(x != x)) return x;
    return (float)(ck_copysign(PIO2_HI, y) - atan_f(1 / y));
}
float ck_atan2f(float y, float x) {
    double a = (double)ck_fabsf(y), b = (double)ck_fabsf(x), hi = a > b ? a : b, lo = a > b ? b : a;
    if (RARE(!(lo > 0 && hi < INF))) return (float)ck_atan2((double)y, (double)x);
    static const double BASE[4][2] = {{0, 1}, {PIO2_HI, -1}, {PI_HI, -1}, {PIO2_HI, 1}};
    const double *w = BASE[(a > b) + 2 * (x < 0)];
    return ck_copysignf((float)(w[0] + w[1] * atan_f(lo / hi)), y);
}

/* base + m * asin(|x|), where for |x| from a half on asin(x) = pi/2 - 2 asin(sqrt((1 - |x|) / 2)).
   Both ways are worked out and one is taken: a jump would be guessed wrong too often. */
FAST double asin_part(double a, dd base, double m, bool big) {
    double z = big ? (1 - a) * 0.5 : a * a;
    dd half = root(z + 0x1p-1000, 0); /* not 0: that can't be divided by */
    double s = big ? half.hi : a, lo = big ? half.lo : 0;
    dd r = fast_sum(base.hi, m * s);
    return r.hi + (r.lo + (base.lo + m * (lo + (s + lo) * z * poly4(ASIN_P, 13, z))));
}
double ck_asin(double x) {
    double a = ck_fabs(x);
    if (RARE(!(a <= 1 && a > 0x1p-27))) return a <= 1 ? x : NOT_A_NUMBER;
    bool big = a >= 0.5;
    return ck_copysign(asin_part(a, (dd){big ? PIO2_HI : 0, big ? PIO2_LO : 0}, big ? -2 : 1, big), x);
}
double ck_acos(double x) {
    double a = ck_fabs(x);
    if (RARE(!(a < 1))) return x == 1 ? 0 : x == -1 ? PI_HI : NOT_A_NUMBER;
    static const double BASE[4][3] = {{PIO2_HI, PIO2_LO, -1}, {PIO2_HI, PIO2_LO, 1}, {0, 0, 2}, {PI_HI, PI_LO, -2}};
    bool big = a >= 0.5;
    const double *w = BASE[2 * big + (x < 0)];
    return asin_part(a, (dd){w[0], w[1]}, w[2], big);
}
FAST double asin_f(double a) { return a + a * (a * a) * poly2(ASINF_P, 7, a * a); } /* |a| up to a half */
float ck_asinf(float x) {
    double y = (double)x, a = ck_fabs(y);
    if (a <= 0.5) return x == 0 ? x : (float)asin_f(y);
    if (RARE(!(a <= 1))) return NOT_A_NUMBER_F;
    return (float)ck_copysign(PIO2_HI - 2 * asin_f(ck_sqrt((1 - a) * 0.5)), y);
}
float ck_acosf(float x) {
    double y = (double)x, a = ck_fabs(y);
    if (a <= 0.5) return (float)(PIO2_HI - asin_f(y));
    if (RARE(!(a <= 1))) return NOT_A_NUMBER_F;
    double r = 2 * asin_f(ck_sqrt((1 - a) * 0.5));
    return (float)(x > 0 ? r : PI_HI - r);
}

/* ---- sinh, cosh, tanh, and back ---- */

typedef struct {
    dd sum, difference;
} pair;
FAST pair exp_pair(double a) { /* e^a + e^-a and e^a - e^-a, for a from 0 to 700 */
    double n;
    int64_t k = nearest(a * E_INV, &n);
    double r = (a - n * E_STEP_HI) - n * E_STEP_LO, r2 = r * r;
    double even = r2 * (0.5 + r2 * 0x1.5555555555555p-5), odd = r + r * r2 * (0x1.5555555555555p-3 + r2 * 0x1.1111111111111p-7);
    const double *up = EXP_T[k & 127], *down = EXP_T[-k & 127];
    double s = at(up[0], k >> 7), t = at(down[0], -k >> 7), sp = s * (up[1] + (even + odd)), tp = t * (down[1] + (even - odd));
    dd x = fast_sum(s, t), y = fast_sum(s, -t);
    return (pair){{x.hi, x.lo + (sp + tp)}, {y.hi, y.lo + (sp - tp)}};
}
static double half_exp(double a) { /* e^a / 2, also where e^a is too large */
    power w = power_e(a, 0);
    w.e--;
    return power_value(w);
}
double ck_sinh(double x) {
    double a = ck_fabs(x);
    if (a < 0.25) return RARE(a < 0x1p-27) ? x : x + x * (x * x) * poly2(SINH_P, 5, x * x);
    if (RARE(!(a < 700))) return x != x ? x : ck_copysign(a < 720 ? half_exp(a) : INF, x);
    dd r = exp_pair(a).difference;
    return ck_copysign(0.5 * (r.hi + r.lo), x);
}
double ck_cosh(double x) {
    double a = ck_fabs(x);
    if (RARE(!(a < 700))) return x != x ? x : a < 720 ? half_exp(a) : INF;
    dd r = exp_pair(a).sum;
    return 0.5 * (r.hi + r.lo);
}
double ck_tanh(double x) {
    double a = ck_fabs(x);
    if (a < 0.25) return RARE(a < 0x1p-27) ? x : x + x * (x * x) * poly2(TANH_P, 8, x * x);
    if (RARE(!(a < 20))) return x != x ? x : ck_copysign(1, x);
    pair p = exp_pair(a);
    dd s = fast_sum(p.difference.hi, p.difference.lo), c = fast_sum(p.sum.hi, p.sum.lo);
    double inv = 1 / c.hi, t = s.hi * inv, err, u = two_prod(t, c.hi, &err);
    return ck_copysign(t + (((s.hi - u) - err) + (s.lo - t * c.lo)) * inv, x);
}
static double ln_twice(double x) { return ln_end(split_log(ck_bits_(x) + ((uint64_t)1 << 52), 0)); } /* log(2x), also where 2x is too large */
double ck_asinh(double x) {
    double a = ck_fabs(x);
    if (a < 0.25) return RARE(a < 0x1p-27) ? x : x + x * (x * x) * poly2(ASINH_P, 9, x * x);
    if (RARE(!(a < 0x1p60))) return a < INF ? ck_copysign(ln_twice(a), x) : x;
    double err, h = two_prod(a, a, &err); /* log(a + sqrt(a*a + 1)) */
    dd u = two_sum(h, 1);
    dd s = root(u.hi, u.lo + err), v = fast_sum(s.hi, a);
    return ck_copysign(ln_of(fast_sum(v.hi, v.lo + s.lo)), x);
}
double ck_acosh(double x) {
    if (RARE(!(x > 1 && x < 0x1p60))) return x == 1 ? 0 : x < 1 ? NOT_A_NUMBER : x < INF ? ln_twice(x) : x;
    double w = x - 1, err; /* log(1 + w + sqrt(w * (2 + w))) */
    dd p = two_sum(2, w);
    double h = two_prod(w, p.hi, &err);
    dd s = root(h, err + w * p.lo), v = two_sum(w, s.hi), one = two_sum(1, v.hi);
    return ln_of(fast_sum(one.hi, one.lo + (v.lo + s.lo)));
}
double ck_atanh(double x) {
    double a = ck_fabs(x);
    if (a < 0.25) return RARE(a < 0x1p-27) ? x : x + x * (x * x) * poly2(ATANH_P, 10, x * x);
    if (RARE(!(a < 1))) return a == 1 ? ck_copysign(INF, x) : x != x ? x : NOT_A_NUMBER;
    dd p = log_of(fast_sum(1, a)), q = log_of(fast_sum(1, -a)), r = two_sum(p.hi, -q.hi);
    return ck_copysign(0.5 * (r.hi + (r.lo + (p.lo - q.lo))), x);
}
float ck_sinhf(float x) {
    double y = (double)x;
    if (ck_fabsf(x) < 0.25f) return x == 0 ? x : (float)(y + y * (y * y) * poly2(SINH_P, 3, y * y));
    if (RARE(!(ck_fabsf(x) < 100))) return x != x ? x : ck_copysignf(INF_F, x);
    return (float)(0.5 * (exp_f(y) - exp_f(-y)));
}
float ck_coshf(float x) {
    if (RARE(!(ck_fabsf(x) < 100))) return x != x ? x : INF_F;
    return (float)(0.5 * (exp_f((double)x) + exp_f(-(double)x)));
}
float ck_tanhf(float x) {
    double y = (double)x;
    if (ck_fabsf(x) < 0.25f) return x == 0 ? x : (float)(y + y * (y * y) * poly2(TANH_P, 8, y * y));
    if (RARE(!(ck_fabsf(x) < 10))) return x != x ? x : ck_copysignf(1, x);
    double e = exp_f(2 * y);
    return (float)((e - 1) / (e + 1));
}
float ck_asinhf(float x) {
    double y = (double)x, a = ck_fabs(y);
    if (a < 0.25) return x == 0 ? x : (float)(y + y * (y * y) * poly2(ASINH_P, 9, y * y));
    if (RARE(!(a < INF))) return x;
    return ck_copysignf((float)log_f(a + ck_sqrt(a * a + 1)), x);
}
float ck_acoshf(float x) {
    if (RARE(!(x >= 1 && x < INF_F))) return x < 1 ? NOT_A_NUMBER_F : x;
    double w = (double)x - 1, v = w + ck_sqrt(w * (w + 2));
    return (float)(v < 0x1p-7 ? v + log_tail(v) : log_f(1 + v));
}
float ck_atanhf(float x) {
    double y = (double)x;
    if (ck_fabsf(x) < 0.25f) return x == 0 ? x : (float)(y + y * (y * y) * poly2(ATANH_P, 10, y * y));
    if (RARE(!(ck_fabsf(x) < 1))) return ck_fabsf(x) == 1 ? ck_copysignf(INF_F, x) : NOT_A_NUMBER_F;
    return (float)(0.5 * log_f((1 + y) / (1 - y)));
}

/* ---- erf ---- */

FAST dd piece(const double *c, int n, double t) { /* a row made by pieces() in ckmath_tables.py */
    return (dd){c[0], c[1] + t * poly2(c + 2, n - 1, t)};
}
FAST dd erf_dd(double x) { /* |x| < 6 */
    double a = ck_fabs(x);
    if (a < 0.5) {
        double z = x * x, err, h = two_prod(x, ERF_P[0], &err);
        return (dd){h, err + x * (ERF_P0_LO + z * poly2(ERF_P + 1, 8, z))};
    }
    int i = (int)(a * 8);
    dd r = piece(ERF_T[i - 4], 10, a * 16 - (double)(2 * i + 1));
    return x < 0 ? (dd){-r.hi, -r.lo} : r;
}
double ck_erf(double x) {
    if (RARE(!(ck_fabs(x) < 6))) return x != x ? x : ck_copysign(1, x);
    if (RARE(ck_fabs(x) < 0x1p-500)) return x * ERF_P[0];
    dd r = erf_dd(x);
    return r.hi + r.lo;
}
double ck_erfc(double x) {
    if (x < 0.5) {
        if (x <= -6) return 2;
        dd e = erf_dd(x), r = two_sum(1, -e.hi);
        return r.hi + (r.lo - e.lo);
    }
    if (RARE(!(x < 27.5))) return x != x ? x : 0;
    uint64_t b = ck_bits_(x);
    int i = (int)((b >> 49) - (0x3fe0000000000000u >> 49));
    dd g = piece(ERFC_T[i], 12, (double)(int64_t)(b & 0x1ffffffffffffu) * 0x1p-48 - 1);
    double err, h = two_prod(x, x, &err), pe;
    power w = power_e(-h, -err);
    double p = two_prod(w.hi, g.hi, &pe);
    pe += (w.hi + w.hi * w.p) * g.lo + p * w.p;
    return RARE(w.e < -1010) ? shift_far(p, pe, w.e) : (p + pe) * at(1, w.e);
}
float ck_erff(float x) { return (float)ck_erf((double)x); }
float ck_erfcf(float x) { return (float)ck_erfc((double)x); }

/* ---- gamma ---- */

FAST dd stirling(double x) { /* log(gamma(x)) for x from 16 to 2^60 */
    dd l = log_dd(ck_bits_(x), 0), m = fast_sum(l.hi, -1);
    double err, y = x - 0.5, h = two_prod(y, m.hi, &err), v = 1 / x;
    dd s = fast_sum(h, LG_C_HI);
    return fast_sum(s.hi, s.lo + (err + y * (m.lo + l.lo) + LG_C_LO + v * poly2(STIRLING, 7, v * v)));
}
double ck_tgamma(double x) {
    double a = ck_fabs(x);
    if (RARE(!(a >= 0x1p-60 && a < 190))) {
        if (a < 1) return 1 / x;
        return x != x || x == INF ? x : x > 0 ? INF : ck_trunc(x) == x ? NOT_A_NUMBER : ck_copysign(0, -ck_sinpi(a));
    }
    double flip = 0; /* below 0: gamma(x) = -pi / (a * sin(pi a) * gamma(a)) */
    if (x < 0) {
        if (ck_trunc(x) == x) return NOT_A_NUMBER;
        flip = -PI_HI / (a * ck_sinpi(a));
    }
    if (a >= 16) {
        dd l = stirling(a);
        if (x > 0) return a > 172 ? INF : power_value(power_e(l.hi, l.lo));
        power w = power_e(-l.hi, -l.lo);
        int up;
        flip = ck_frexp(flip, &up);
        return shift_far(w.hi * flip, w.hi * flip * w.p, w.e + up);
    }
    double y = a, p = 1, e = 0;
    while (y >= 2) { /* gamma(y + 1) = y * gamma(y) */
        double err, q;
        y -= 1;
        q = two_prod(p, y, &err);
        e = e * y + err;
        p = q;
    }
    double t = a < 1 ? a : y - 1; /* from 0 to 1 */
    int i = (int)(t * 16);
    dd g = piece(GAMMA_T[i], 10, t * 32 - (double)(2 * i + 1));
    double err, q = two_prod(p, g.hi, &err);
    err += p * g.lo + e * g.hi;
    if (a < 1) { /* gamma(a) = gamma(a + 1) / a */
        double r = q / a, re, u = two_prod(r, a, &re), lo = (((q - u) - re) + err) / a;
        return x > 0 ? r + lo : flip / (r + lo);
    }
    return x > 0 ? q + err : flip / (q + err);
}
static double lgamma_up(double x) { /* above 0 */
    if (x >= 16) {
        if (x > 0x1p60) return x * (ck_ln(x) - 1);
        dd s = stirling(x);
        return s.hi + s.lo;
    }
    if (x < 0.5) { /* lgamma(x) = lgamma(x + 1) - log(x) */
        int i = (int)(x * 8);
        dd g = piece(LGR_T[i], 11, x * 16 - (double)(2 * i + 1)), l = log_dd(ck_bits_(x), 0);
        return -l.hi + (x * (x - 1) * (g.hi + g.lo) - l.lo);
    }
    if (x < 1) {
        int i = (int)(x * 16);
        dd g = piece(LGS_T[i - 8], 11, x * 32 - (double)(2 * i + 1));
        return (x - 1) * (x - 2) * (g.hi + g.lo);
    }
    uint64_t b = ck_bits_(x);
    int i = (int)((b >> 49) - (0x3ff0000000000000u >> 49));
    double t = (double)(int64_t)(b & 0x1ffffffffffffu) * 0x1p-48 - 1;
    dd g = piece(x < 4 ? LGR_T[i] : LG_T[i - 16], 11, t);
    return x < 4 ? (x - 1) * (x - 2) * (g.hi + g.lo) + 0.0 : g.hi + g.lo; /* + 0: never -0 */
}
double ck_lgamma(double x) {
    if (x > 0x1p-1022) return x == INF ? x : lgamma_up(x);
    if (x != x) return x;
    double a = -x;
    if (a < 0x1p-60) return -ck_ln(ck_fabs(x)); /* 0 gives infinity */
    if (a >= 0x1p52 || ck_trunc(a) == a) return INF;
    return ck_ln(PI_HI / ck_fabs(a * ck_sinpi(a))) - lgamma_up(a);
}
float ck_tgammaf(float x) { return (float)ck_tgamma((double)x); }
float ck_lgammaf(float x) { return (float)ck_lgamma((double)x); }

/* ---- Remainders ---- */

double ck_fmod(double x, double y) {
    double a = ck_fabs(x), b = ck_fabs(y);
    if (a < b) return x;
    if (RARE(!(b > 0x1p-900 && a < 0x1p1000 && b < INF))) return fmod(x, y);
    double q = ck_trunc(a / b);
    if (RARE(!(q < 0x1p26))) return fmod(x, y);
    double h = HALF(b), r = (a - q * h) - q * (b - h); /* every step is exact */
    if (r < 0) r += b;                                /* a / b was rounded up to a whole number */
    return ck_copysign(r, x);
}
double ck_remainder(double x, double y) {
    double a = ck_fabs(x), b = ck_fabs(y);
    if (RARE(!(b > 0x1p-900 && a < 0x1p1000 && b < 0x1p1000))) return remainder(x, y);
    double q = ck_trunc(a / b);
    if (RARE(!(q < 0x1p26))) return remainder(x, y);
    double h = HALF(b), r = (a - q * h) - q * (b - h);
    if (r < 0) r += b, q -= 1;
    /* Closer to the next multiple? Exactly between two: the even one */
    double half = 0.5 * b;
    uint64_t next = (uint64_t)-(int64_t)((r > half) | ((r == half) & (int)((int64_t)q & 1))); /* all ones or 0, not a jump */
    r -= ck_from_bits_(ck_bits_(b) & next);
    return ck_from_bits_(ck_bits_(r) ^ (ck_bits_(x) & 0x8000000000000000u));
}
float ck_fmodf(float x, float y) { return (float)ck_fmod((double)x, (double)y); }
float ck_remainderf(float x, float y) { return (float)ck_remainder((double)x, (double)y); }

/* a + b, where the last bit is 1 when something was rounded off. Rounding that once more goes right. */
FAST double sum_sticky(double a, double b) {
    dd s = two_sum(a, b);
    uint64_t u = ck_bits_(s.hi);
    if (s.lo != 0 && !(u & 1)) u += (s.lo > 0) == (s.hi > 0) ? 1 : UINT64_MAX;
    return ck_from_bits_(u);
}
#if !defined __FMA__ && !defined _UCRT
/* x*y + z near the largest or smallest numbers: done near 1 and then moved back */
static __attribute__((noinline)) double fma_far(double x, double y, double z) {
    if (x == 0 || y == 0 || !(ck_fabs(x) < INF && ck_fabs(y) < INF && ck_fabs(z) < INF)) return ck_fabs(z) == INF && ck_fabs(x) < INF && ck_fabs(y) < INF ? z : x * y + z;
    int ex, ey, ez;
    double fx = ck_frexp(x, &ex), fy = ck_frexp(y, &ey), fz = ck_frexp(z, &ez);
    int e = ex + ey;
    if (z != 0 && ez - e > 200) return z;                           /* far too small to change z */
    fz = z == 0 ? 0 : ez - e < -200 ? ck_copysign(0x1p-200, z) : ck_ldexp(fz, ez - e); /* only its sign matters there */
    double pe, p = two_prod(fx, fy, &pe);
    dd s = two_sum(fz, pe), t = two_sum(p, s.hi);
    double rest = sum_sticky(t.lo, s.lo), v = t.hi + rest;
    if (v == 0) return 0;
    int ev;
    ck_frexp(v, &ev);
    ev += e; /* the result is below 2^ev */
    if (ev > 1024) return ck_copysign(INF, v);
    if (ev < -1074) return ck_copysign(0, v);
    if (ev <= -1022) { /* add a number that makes the rounding happen at the last digit there is */
        double c = ck_copysign(ck_ldexp(1, -1022 - e), v);
        dd w = two_sum(c, t.hi);
        v = (w.hi + sum_sticky(w.lo, rest)) - c;
        if (v == 0) return ck_copysign(0, c);
    }
    int half = e / 2;
    return ck_ldexp(ck_ldexp(v, half), e - half);
}
#endif
double ck_fma(double x, double y, double z) {
#ifdef __FMA__
    return __builtin_fma(x, y, z);
#elif defined _UCRT /* newer compilers come with a C library that has it right */
    return fma(x, y, z);
#else
    double a = ck_fabs(x), b = ck_fabs(y), m = a * b;
    if (RARE(!(m > 0x1p-900 && m < 0x1p900 && a < 0x1p900 && b < 0x1p900 && ck_fabs(z) < 0x1p900))) return fma_far(x, y, z);
    double pe, p = two_prod(x, y, &pe);
    dd s = two_sum(z, pe), t = two_sum(p, s.hi);
    return t.hi + sum_sticky(t.lo, s.lo);
#endif
}
float ck_fmaf(float x, float y, float z) {
    double p = (double)x * (double)y, a = (double)z; /* exact */
    if (RARE(!(ck_fabs(p) < INF && ck_fabs(a) < INF))) return (float)(p + a);
    return (float)sum_sticky(p, a);
}

/* ---- Chances ---- */

double ck_sigmoid(double x) {
    if (x < -40) return ck_exp(x);
    return 1 / (1 + ck_exp(-x));
}
double ck_logit(double p) {
    if (p > 0.25 && p < 0.75) return 2 * ck_atanh(2 * p - 1); /* exact near a half, where the answer is near 0 */
    return ck_ln(p / (1 - p));
}
double ck_softplus(double x) { return x > 0 ? x + ck_log1p(ck_exp(-x)) : ck_log1p(ck_exp(x)); }
double ck_norm_cdf(double x) {
    double err, y = two_prod(-x, ROOT_HALF_HI, &err), c = 0.5 * ck_erfc(y);
    if (y < 0.5 || !(y < 27)) return c;
    /* y is rounded, and far from 0 that shows. erfc falls by about this part of itself per step: */
    return c - c * (y + ck_sqrt(y * y + 1.4)) * (err - x * ROOT_HALF_LO);
}

/* ---- Whole numbers ---- */

uint64_t ck_gcd(uint64_t a, uint64_t b) {
    if (!a || !b) return a | b;
    int twos = __builtin_ctzll(a | b);
    a >>= __builtin_ctzll(a);
    do {
        b >>= __builtin_ctzll(b);
        uint64_t small = a < b ? a : b;
        b = a < b ? b - a : a - b;
        a = small;
    } while (b);
    return a << twos;
}
uint64_t ck_isqrt(uint64_t x) {
    uint64_t r = (uint64_t)ck_sqrt((double)x); /* at most 1 too large */
    return r > 4294967295u || r * r > x ? r - 1 : r;
}
bool ck_ipow(int64_t base, unsigned power, int64_t *out) {
    int64_t r = 1;
    for (;;) {
        if (power & 1 && __builtin_mul_overflow(r, base, &r)) return false;
        if (!(power >>= 1)) break;
        if (__builtin_mul_overflow(base, base, &base)) return false;
    }
    *out = r;
    return true;
}

/* ---- Many numbers ---- */

/* Four sums side by side: the processor adds new numbers while it still works on the last ones. l holds what was
   rounded off. */
double ck_sum(const double *x, size_t n) {
    size_t i = 0;
    double s[4] = {0}, l[4] = {0}, plain = 0;
#ifdef CK_X86_SIMD
    __m128d s0 = _mm_setzero_pd(), s1 = s0, l0 = s0, l1 = s0;
#define ADD(s, l, v)                                                                             \
    {                                                                                            \
        __m128d a = (v), t = _mm_add_pd(s, a), d = _mm_sub_pd(t, s);                             \
        l = _mm_add_pd(l, _mm_add_pd(_mm_sub_pd(s, _mm_sub_pd(t, d)), _mm_sub_pd(a, d))), s = t; \
    }
    for (; i + 4 <= n; i += 4) {
        ADD(s0, l0, _mm_loadu_pd(x + i))
        ADD(s1, l1, _mm_loadu_pd(x + i + 2))
    }
#undef ADD
    _mm_storeu_pd(s, s0), _mm_storeu_pd(s + 2, s1), _mm_storeu_pd(l, l0), _mm_storeu_pd(l + 2, l1);
#else
    for (; i + 4 <= n; i += 4) {
        for (int k = 0; k < 4; k++) {
            dd t = two_sum(s[k], x[i + (size_t)k]);
            s[k] = t.hi, l[k] += t.lo;
        }
    }
#endif
    dd r = {0, 0};
    for (int k = 0; k < 4; k++) {
        dd t = two_sum(r.hi, s[k]);
        r = (dd){t.hi, r.lo + t.lo + l[k]};
        plain += s[k];
    }
    for (; i < n; i++) {
        dd t = two_sum(r.hi, x[i]);
        r = (dd){t.hi, r.lo + t.lo};
        plain += x[i];
    }
    return ck_fabs(plain) < INF ? r.hi + r.lo : plain; /* what is rounded off next to infinity is not a number */
}
double ck_sumf(const float *x, size_t n) {
#ifdef CK_X86_SIMD
    __m128d s0 = _mm_setzero_pd(), s1 = s0, s2 = s0, s3 = s0;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m128 a = _mm_loadu_ps(x + i), b = _mm_loadu_ps(x + i + 4);
        s0 = _mm_add_pd(s0, _mm_cvtps_pd(a)), s1 = _mm_add_pd(s1, _mm_cvtps_pd(_mm_movehl_ps(a, a)));
        s2 = _mm_add_pd(s2, _mm_cvtps_pd(b)), s3 = _mm_add_pd(s3, _mm_cvtps_pd(_mm_movehl_ps(b, b)));
    }
    __m128d t = _mm_add_pd(_mm_add_pd(s0, s1), _mm_add_pd(s2, s3));
    double r = _mm_cvtsd_f64(t) + _mm_cvtsd_f64(_mm_unpackhi_pd(t, t));
    for (; i < n; i++) r += (double)x[i];
    return r;
#else
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) s0 += x[i], s1 += x[i + 1], s2 += x[i + 2], s3 += x[i + 3];
    double r = (s0 + s1) + (s2 + s3);
    for (; i < n; i++) r += (double)x[i];
    return r;
#endif
}
double ck_mean(const double *x, size_t n) { return n ? ck_sum(x, n) / (double)n : NOT_A_NUMBER; }
double ck_meanf(const float *x, size_t n) { return n ? ck_sumf(x, n) / (double)n : NOT_A_NUMBER; }

/* The square root of the average squared distance from the mean */
#ifdef CK_X86_SIMD
#define STDDEV(name, T, mean_of, TWO)                                                                        \
    double name(const T *x, size_t n) {                                                                      \
        if (!n) return NOT_A_NUMBER;                                                                         \
        double m = mean_of(x, n);                                                                            \
        __m128d mm = _mm_set1_pd(m), q0 = _mm_setzero_pd(), q1 = q0;                                         \
        size_t i = 0;                                                                                        \
        for (; i + 4 <= n; i += 4) {                                                                         \
            __m128d d0 = _mm_sub_pd(TWO(x + i), mm), d1 = _mm_sub_pd(TWO(x + i + 2), mm);                    \
            q0 = _mm_add_pd(q0, _mm_mul_pd(d0, d0)), q1 = _mm_add_pd(q1, _mm_mul_pd(d1, d1));                \
        }                                                                                                    \
        double q[4];                                                                                         \
        _mm_storeu_pd(q, q0), _mm_storeu_pd(q + 2, q1);                                                      \
        for (; i < n; i++) q[0] += ((double)x[i] - m) * ((double)x[i] - m);                                  \
        return ck_sqrt(((q[0] + q[1]) + (q[2] + q[3])) / (double)n);                                         \
    }
#define TWO_FLOATS(p) _mm_cvtps_pd(_mm_loadl_pi(_mm_setzero_ps(), (const __m64 *)(const void *)(p)))
STDDEV(ck_stddev, double, ck_mean, _mm_loadu_pd)
STDDEV(ck_stddevf, float, ck_meanf, TWO_FLOATS)
#undef TWO_FLOATS
#undef STDDEV
#else
#define STDDEV(name, T, mean_of)                                                                             \
    double name(const T *x, size_t n) {                                                                      \
        if (!n) return NOT_A_NUMBER;                                                                         \
        double m = mean_of(x, n), q[4] = {0};                                                                \
        size_t i = 0;                                                                                        \
        for (; i + 4 <= n; i += 4)                                                                           \
            for (int k = 0; k < 4; k++) {                                                                    \
                double d = (double)x[i + (size_t)k] - m;                                                     \
                q[k] += d * d;                                                                               \
            }                                                                                                \
        for (; i < n; i++) q[0] += ((double)x[i] - m) * ((double)x[i] - m);                                  \
        return ck_sqrt(((q[0] + q[1]) + (q[2] + q[3])) / (double)n);                                         \
    }
STDDEV(ck_stddev, double, ck_mean)
STDDEV(ck_stddevf, float, ck_meanf)
#undef STDDEV
#endif

double ck_corr(const double *x, const double *y, size_t n) {
    if (n < 2) return NOT_A_NUMBER;
    double mx = ck_mean(x, n), my = ck_mean(y, n), sxy = 0, sxx = 0, syy = 0;
    for (size_t i = 0; i < n; i++) sxy += (x[i] - mx) * (y[i] - my), sxx += (x[i] - mx) * (x[i] - mx), syy += (y[i] - my) * (y[i] - my);
    if (!(sxx > 0) || !(syy > 0)) return NOT_A_NUMBER;
    double r = sxy / __builtin_sqrt(sxx * syy);
    return r > 1 ? 1 : r < -1 ? -1 : r;
}
typedef struct ranked {
    double v;
    size_t at;
} ranked;
static int by_value(const void *a, const void *b) {
    const ranked *x = a, *y = b;
    return x->v < y->v ? -1 : x->v > y->v ? 1 : x->at < y->at ? -1 : x->at > y->at;
}
static double *ranks(const double *x, size_t n) { /* 1 for the smallest; equal ones get the average of their places */
    ranked *v = ck_alloc(n * sizeof *v);
    double *r = ck_alloc(n * sizeof *r);
    for (size_t i = 0; i < n; i++) v[i] = (ranked){x[i], i};
    qsort(v, n, sizeof *v, by_value);
    for (size_t i = 0, j; i < n; i = j + 1) {
        for (j = i; j + 1 < n && v[j + 1].v == v[i].v;) j++;
        for (size_t k = i; k <= j; k++) r[v[k].at] = (double)(i + j) / 2 + 1;
    }
    free(v);
    return r;
}
double ck_rank_corr(const double *x, const double *y, size_t n) {
    if (n < 2) return NOT_A_NUMBER;
    for (size_t i = 0; i < n; i++)
        if (x[i] != x[i] || y[i] != y[i]) return NOT_A_NUMBER;
    double *rx = ranks(x, n), *ry = ranks(y, n), r = ck_corr(rx, ry, n);
    free(rx), free(ry);
    return r;
}
/* A copy of x with number k in its sorted place: nothing before it is larger, nothing after it smaller. */
static double *copy_split_at(const double *x, size_t n, size_t k) {
    double *v = ck_alloc(n * sizeof *v);
    memcpy(v, x, n * sizeof *v);
    size_t lo = 0, hi = n - 1;
    uint64_t pick = 1;
    while (lo < hi) { /* split around a number from somewhere in it, go on with the side that has the middle */
        pick = pick * 0x5851f42d4c957f2du + 1;
        size_t at_p = lo + (size_t)((pick >> 33) % (hi - lo + 1)), i = lo, j = hi;
        double p = v[at_p];
        v[at_p] = v[lo], v[lo] = p;
        for (;; i++, j--) {
            while (v[i] < p) i++;
            while (v[j] > p) j--;
            if (i >= j) break;
            double t = v[i];
            v[i] = v[j], v[j] = t;
        }
        if (k <= j) hi = j; /* lo..j is at most p, the rest at least p */
        else lo = j + 1;
    }
    return v;
}
double ck_median(const double *x, size_t n) {
    if (!n) return NOT_A_NUMBER;
    for (size_t i = 0; i < n; i++)
        if (x[i] != x[i]) return x[i];
    size_t k = n / 2;
    double *v = copy_split_at(x, n, k), m = v[k];
    if (n % 2 == 0) { /* between the two in the middle */
        double below = v[0];
        for (size_t i = 1; i < k; i++) below = v[i] > below ? v[i] : below;
        if (below != m) m = 0.5 * below + 0.5 * m;
    }
    free(v);
    return m;
}
double ck_percentile(const double *x, size_t n, double percent) {
    if (!n || percent != percent) return NOT_A_NUMBER;
    for (size_t i = 0; i < n; i++)
        if (x[i] != x[i]) return x[i];
    double at = (percent < 0 ? 0 : percent > 100 ? 100 : percent) / 100 * (double)(n - 1);
    size_t k = (size_t)at;
    double part = at - (double)k, *v = copy_split_at(x, n, k), m = v[k];
    if (part > 0) { /* then there is a number after k */
        double above = v[k + 1];
        for (size_t i = k + 2; i < n; i++) above = v[i] < above ? v[i] : above;
        if (above != m) m = (1 - part) * m + part * above;
    }
    free(v);
    return m;
}
/* The sums are variables of their own, not an array: the compiler would keep an array in memory, which is far slower. */
#ifdef CK_X86_SIMD
double ck_dot(const double *a, const double *b, size_t n) {
    __m128d s0 = _mm_setzero_pd(), s1 = s0, s2 = s0, s3 = s0;
    size_t i = 0;
#define MORE(s, k) s = _mm_add_pd(s, _mm_mul_pd(_mm_loadu_pd(a + i + (k)), _mm_loadu_pd(b + i + (k))));
    for (; i + 8 <= n; i += 8) {
        MORE(s0, 0)
        MORE(s1, 2)
        MORE(s2, 4)
        MORE(s3, 6)
    }
#undef MORE
    __m128d t = _mm_add_pd(_mm_add_pd(s0, s1), _mm_add_pd(s2, s3));
    double r = _mm_cvtsd_f64(t) + _mm_cvtsd_f64(_mm_unpackhi_pd(t, t));
    for (; i < n; i++) r += a[i] * b[i];
    return r;
}

/* Two ways to the same 16 running sums, added up in the same order, so every processor gets the same answer: */
FAST float dotf_end(__m128 t, const float *a, const float *b, size_t i, size_t n) {
    t = _mm_add_ps(t, _mm_movehl_ps(t, t));
    float r = _mm_cvtss_f32(_mm_add_ss(t, _mm_shuffle_ps(t, t, 1)));
    for (; i < n; i++) r += a[i] * b[i];
    return r;
}
float ck_dotf_by4_(const float *a, const float *b, size_t n) { /* not static: the test compares the two */
    __m128 s0 = _mm_setzero_ps(), s1 = s0, s2 = s0, s3 = s0;
    size_t i = 0;
#define MORE(s, k) s = _mm_add_ps(s, _mm_mul_ps(_mm_loadu_ps(a + i + (k)), _mm_loadu_ps(b + i + (k))));
    for (; i + 16 <= n; i += 16) {
        MORE(s0, 0)
        MORE(s1, 4)
        MORE(s2, 8)
        MORE(s3, 12)
    }
#undef MORE
    return dotf_end(_mm_add_ps(_mm_add_ps(s0, s1), _mm_add_ps(s2, s3)), a, b, i, n);
}
/* Nearly every PC since 2011. Without FMA, which would round differently. */
__attribute__((target("avx"))) static float dotf_by8(const float *a, const float *b, size_t n) {
    __m256 s01 = _mm256_setzero_ps(), s23 = s01;
    size_t i = 0;
    for (; i + 16 <= n; i += 16) {
        s01 = _mm256_add_ps(s01, _mm256_mul_ps(_mm256_loadu_ps(a + i), _mm256_loadu_ps(b + i)));
        s23 = _mm256_add_ps(s23, _mm256_mul_ps(_mm256_loadu_ps(a + i + 8), _mm256_loadu_ps(b + i + 8)));
    }
    __m128 x = _mm_add_ps(_mm256_castps256_ps128(s01), _mm256_extractf128_ps(s01, 1));
    __m128 y = _mm_add_ps(_mm256_castps256_ps128(s23), _mm256_extractf128_ps(s23, 1));
    return dotf_end(_mm_add_ps(x, y), a, b, i, n);
}
float ck_dotf(const float *a, const float *b, size_t n) {
    return __builtin_cpu_supports("avx") ? dotf_by8(a, b, n) : ck_dotf_by4_(a, b, n);
}

void ck_to_bytesf(const float *x, uint8_t *out, size_t n) {
    const __m128 zero = _mm_setzero_ps(), top = _mm_set1_ps(255);
    size_t i = 0;
#define FOUR(k) _mm_cvtps_epi32(_mm_min_ps(_mm_max_ps(_mm_loadu_ps(x + i + (k)), zero), top))
    for (; i + 16 <= n; i += 16)
        _mm_storeu_si128((__m128i *)(out + i), _mm_packus_epi16(_mm_packs_epi32(FOUR(0), FOUR(4)), _mm_packs_epi32(FOUR(8), FOUR(12))));
#undef FOUR
    for (; i < n; i++) out[i] = ck_to_bytef(x[i]);
}

/* The processor's min and max give their second number when one of the two is not a number, so that one is skipped */
bool ck_range(const double *x, size_t n, double *lo, double *hi) {
    __m128d l = _mm_set1_pd(INF), h = _mm_set1_pd(-INF), l2 = l, h2 = h;
    size_t i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128d a = _mm_loadu_pd(x + i), b = _mm_loadu_pd(x + i + 2);
        l = _mm_min_pd(a, l), h = _mm_max_pd(a, h), l2 = _mm_min_pd(b, l2), h2 = _mm_max_pd(b, h2);
    }
    for (; i < n; i++) l = _mm_min_pd(_mm_set1_pd(x[i]), l), h = _mm_max_pd(_mm_set1_pd(x[i]), h);
    l = _mm_min_pd(l, l2), h = _mm_max_pd(h, h2);
    double a = _mm_cvtsd_f64(_mm_min_sd(l, _mm_unpackhi_pd(l, l))), b = _mm_cvtsd_f64(_mm_max_sd(h, _mm_unpackhi_pd(h, h)));
    if (a > b) return false;
    *lo = a, *hi = b;
    return true;
}
bool ck_rangef(const float *x, size_t n, float *lo, float *hi) {
    __m128 l = _mm_set1_ps(INF_F), h = _mm_set1_ps(-INF_F), l2 = l, h2 = h;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        __m128 a = _mm_loadu_ps(x + i), b = _mm_loadu_ps(x + i + 4);
        l = _mm_min_ps(a, l), h = _mm_max_ps(a, h), l2 = _mm_min_ps(b, l2), h2 = _mm_max_ps(b, h2);
    }
    for (; i < n; i++) l = _mm_min_ps(_mm_set1_ps(x[i]), l), h = _mm_max_ps(_mm_set1_ps(x[i]), h);
    l = _mm_min_ps(l, l2), h = _mm_max_ps(h, h2);
    l = _mm_min_ps(l, _mm_movehl_ps(l, l)), h = _mm_max_ps(h, _mm_movehl_ps(h, h));
    float a = _mm_cvtss_f32(_mm_min_ss(l, _mm_shuffle_ps(l, l, 1))), b = _mm_cvtss_f32(_mm_max_ss(h, _mm_shuffle_ps(h, h, 1)));
    if (a > b) return false;
    *lo = a, *hi = b;
    return true;
}
#else
double ck_dot(const double *a, const double *b, size_t n) {
    double s0 = 0, s1 = 0, s2 = 0, s3 = 0, s4 = 0, s5 = 0, s6 = 0, s7 = 0;
    size_t i = 0;
    for (; i + 8 <= n; i += 8) {
        s0 += a[i] * b[i], s1 += a[i + 1] * b[i + 1], s2 += a[i + 2] * b[i + 2], s3 += a[i + 3] * b[i + 3];
        s4 += a[i + 4] * b[i + 4], s5 += a[i + 5] * b[i + 5], s6 += a[i + 6] * b[i + 6], s7 += a[i + 7] * b[i + 7];
    }
    double r = ((s0 + s2) + (s4 + s6)) + ((s1 + s3) + (s5 + s7));
    for (; i < n; i++) r += a[i] * b[i];
    return r;
}
float ck_dotf_by4_(const float *a, const float *b, size_t n) {
    float s[16] = {0};
    size_t i = 0;
    for (; i + 16 <= n; i += 16)
        for (int k = 0; k < 16; k++) s[k] += a[i + (size_t)k] * b[i + (size_t)k];
    float t[4];
    for (int k = 0; k < 4; k++) t[k] = (s[k] + s[k + 4]) + (s[k + 8] + s[k + 12]);
    float r = (t[0] + t[2]) + (t[1] + t[3]);
    for (; i < n; i++) r += a[i] * b[i];
    return r;
}
float ck_dotf(const float *a, const float *b, size_t n) { return ck_dotf_by4_(a, b, n); }
void ck_to_bytesf(const float *x, uint8_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = ck_to_bytef(x[i]);
}
bool ck_range(const double *x, size_t n, double *lo, double *hi) {
    double a = INF, b = -INF;
    for (size_t i = 0; i < n; i++) {
        if (x[i] < a) a = x[i];
        if (x[i] > b) b = x[i];
    }
    if (a > b) return false;
    *lo = a, *hi = b;
    return true;
}
bool ck_rangef(const float *x, size_t n, float *lo, float *hi) {
    float a = INF_F, b = -INF_F;
    for (size_t i = 0; i < n; i++) {
        if (x[i] < a) a = x[i];
        if (x[i] > b) b = x[i];
    }
    if (a > b) return false;
    *lo = a, *hi = b;
    return true;
}
#endif

/* ---- Random numbers: xoshiro256++ by David Blackman and Sebastiano Vigna, started by Vigna's splitmix64. Both are in
   the public domain. ---- */

FAST uint64_t turn(uint64_t x, int by) { return x << by | x >> (64 - by); }

ck_rand ck_rand_seed(uint64_t seed) {
    ck_rand r;
    for (int i = 0; i < 4; i++) {
        uint64_t z = (seed += 0x9e3779b97f4a7c15u);
        z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9u;
        z = (z ^ z >> 27) * 0x94d049bb133111ebu;
        r.s[i] = z ^ z >> 31;
    }
    return r;
}
ck_rand ck_rand_any(void) {
#ifdef _WIN32
    static volatile LONG64 calls;
    LARGE_INTEGER t;
    FILETIME now;
    QueryPerformanceCounter(&t);
    GetSystemTimeAsFileTime(&now);
    uint64_t s = (uint64_t)t.QuadPart ^ ((uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime) * 0xd6e8feb86659fd93u;
    s ^= ((uint64_t)GetCurrentProcessId() << 32 | GetCurrentThreadId()) * 0xa0761d6478bd642fu;
    return ck_rand_seed(s + (uint64_t)InterlockedIncrement64(&calls) * 0xe7037ed1a0b428dbu);
#else
    static atomic_uint_fast64_t calls;
    uint64_t s = 0;
#ifdef CK_HAVE_ARC4RANDOM
    arc4random_buf(&s, sizeof s);
#elif defined(CK_HAVE_GETRANDOM)
    if (getrandom(&s, sizeof s, 0) != (ssize_t)sizeof s) s = 0;
#endif
    struct timespec mono = {0}, real = {0};
    clock_gettime(CLOCK_MONOTONIC, &mono);
    clock_gettime(CLOCK_REALTIME, &real);
    s ^= ((uint64_t)mono.tv_sec * 1000000000ull + (uint64_t)mono.tv_nsec) * 0xd6e8feb86659fd93u;
    s ^= ((uint64_t)real.tv_sec * 1000000000ull + (uint64_t)real.tv_nsec) * 0x9e3779b97f4a7c15u;
    s ^= ((uint64_t)(unsigned long)getpid() << 32 ^ (uintptr_t)pthread_self()) * 0xa0761d6478bd642fu;
    return ck_rand_seed(s + (uint64_t)(atomic_fetch_add(&calls, 1) + 1) * 0xe7037ed1a0b428dbu);
#endif
}
uint64_t ck_rand_next(ck_rand *r) {
    uint64_t *s = r->s, out = turn(s[0] + s[3], 23) + s[0], t = s[1] << 17;
    s[2] ^= s[0], s[3] ^= s[1], s[1] ^= s[2], s[0] ^= s[3], s[2] ^= t, s[3] = turn(s[3], 45);
    return out;
}
uint64_t ck_rand_below(ck_rand *r, uint64_t n) {
    if (!n) return 0;
    u128 m = (u128)ck_rand_next(r) * n;
    if ((uint64_t)m < n) /* some results would come up once more than others: draw again for those */
        for (uint64_t skip = (0 - n) % n; (uint64_t)m < skip;) m = (u128)ck_rand_next(r) * n;
    return (uint64_t)(m >> 64);
}
double ck_rand_01(ck_rand *r) { return (double)(int64_t)(ck_rand_next(r) >> 11) * 0x1p-53; }
double ck_rand_between(ck_rand *r, double lo, double hi) {
    double x = ck_lerp(lo, hi, ck_rand_01(r));
    return x < hi || hi <= lo ? x : lo; /* rounding can reach hi */
}
double ck_rand_normal(ck_rand *r) {
    double out = ck_sqrt(-2 * ck_ln(1 - ck_rand_01(r))); /* 1 - x is never 0 */
    return out * ck_cospi(2 * ck_rand_01(r));
}
void ck_rand_order(ck_rand *r, size_t *out, size_t n) {
    for (size_t i = 0; i < n; i++) out[i] = i;
    ck_rand_shuffle(r, out, n, sizeof *out);
}
size_t ck_rand_some(ck_rand *r, size_t n, size_t k, size_t *out) {
    if (k > n) k = n;
    if (k * 4 >= n) { /* many of them: shuffle all and keep the first */
        size_t *all = ck_alloc((n ? n : 1) * sizeof *all);
        ck_rand_order(r, all, n);
        memcpy(out, all, k * sizeof *out);
        free(all);
        return k;
    }
    for (size_t have = 0; have < k;) { /* few of many: draw again when one was drawn before */
        size_t x = (size_t)ck_rand_below(r, n), i = 0;
        while (i < have && out[i] != x) i++;
        if (i == have) out[have++] = x;
    }
    return k;
}
void ck_rand_shuffle(ck_rand *r, void *items, size_t n, size_t size) {
    char *p = items, tmp[64];
    for (size_t i = n; i > 1; i--) {
        char *a = p + (i - 1) * size, *b = p + (size_t)ck_rand_below(r, i) * size;
        for (size_t left = a == b ? 0 : size; left;) {
            size_t k = left < sizeof tmp ? left : sizeof tmp;
            memcpy(tmp, a, k), memcpy(a, b, k), memcpy(b, tmp, k);
            a += k, b += k, left -= k;
        }
    }
}
