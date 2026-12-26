/* t_ckmath.c - ckmath against the exact answers: gcc's 128-bit numbers (libquadmath), rounded.
   "Off by" counts steps of the last digit of the exact answer. The best any rounding can do is 0.5. */
#include <quadmath.h>
#include <stdio.h>
#include <stdlib.h>

#include "ckmath.h"
#include "ckpath.h"
#include "ckrun.h"
#include "cklog.h"
#include "ckmap.h"
#include "cksort.h"
#include "ctest.h"

typedef __float128 quad;
static ck_rand rnd;

static double off(double v, quad q) {
    double r = (double)q;
    if (r != r || v != v) return (r != r) == (v != v) ? 0 : 1e300;
    if (__builtin_isinf(r) || __builtin_isinf(v)) {
        if (r == v) return 0;
        if (!__builtin_isinf(r)) return 1e300;
        q = r > 0 ? 0x1p1024Q : -0x1p1024Q; /* the largest number is one step from infinity */
    }
    int e = 0;
    if (r != 0) ck_frexp(__builtin_isinf(r) ? 0x1p1023 : r, &e);
    if (e < -1021 || r == 0) e = -1021;
    return (double)(fabsq((quad)v - q) / scalbnq(1, e - 53));
}
static double offf(float v, quad q) {
    float r = (float)q;
    if (r != r || v != v) return (r != r) == (v != v) ? 0 : 1e300;
    if (__builtin_isinf(r) || __builtin_isinf(v)) return r == v ? 0 : 1e300;
    int e = 0;
    if (r != 0) ck_frexpf(r, &e);
    if (e < -125 || r == 0) e = -125;
    return (double)(fabsq((quad)v - q) / scalbnq(1, e - 24));
}

/* Compares n random numbers from lo to hi, and the same again with sizes spread evenly: as many near 0.001 as near
   1000. Says where the worst one is. */
typedef struct {
    double worst, x, y;
} worst;
static double pick(double lo, double hi, int i) {
    if (i % 2 || (lo <= 0 && hi <= 0)) return ck_rand_between(&rnd, lo, hi);
    double top = ck_fmax(ck_fabs(lo), ck_fabs(hi)), low = lo > 0 ? lo : top * 0x1p-40;
    double v = low * ck_pow(top / low, ck_rand_01(&rnd));
    if (lo < 0 && ck_rand_next(&rnd) & 1) v = -v;
    return ck_clamp(v, lo, hi);
}
static worst worst1(double (*f)(double), quad (*q)(quad), double lo, double hi, int n) {
    worst w = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        double x = pick(lo, hi, i), u = off(f(x), q((quad)x));
        if (u > w.worst) w = (worst){u, x, 0};
    }
    return w;
}
static worst worst1f(float (*f)(float), quad (*q)(quad), double lo, double hi, int n) {
    worst w = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        float x = (float)pick(lo, hi, i);
        double u = offf(f(x), q((quad)x));
        if (u > w.worst) w = (worst){u, (double)x, 0};
    }
    return w;
}
static worst worst2(double (*f)(double, double), quad (*q)(quad, quad), double lo, double hi, double lo2, double hi2, int n) {
    worst w = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        double x = pick(lo, hi, i), y = pick(lo2, hi2, i / 2), u = off(f(x, y), q((quad)x, (quad)y));
        if (u > w.worst) w = (worst){u, x, y};
    }
    return w;
}
static worst worst2f(float (*f)(float, float), quad (*q)(quad, quad), double lo, double hi, double lo2, double hi2, int n) {
    worst w = {0, 0, 0};
    for (int i = 0; i < n; i++) {
        float x = (float)pick(lo, hi, i), y = (float)pick(lo2, hi2, i / 2);
        double u = offf(f(x, y), q((quad)x, (quad)y));
        if (u > w.worst) w = (worst){u, (double)x, (double)y};
    }
    return w;
}
static bool within(const char *name, worst w, double limit) {
    if (w.worst <= limit) return true;
    printf("  %s is off by %.4g (allowed: %g) at %.17g, %.17g\n", name, w.worst, limit, w.x, w.y);
    return false;
}

/* x*y + z rounded once. gcc's own fmaq is sometimes wrong. x*y is exact, and what adding z rounds off goes into the last
   bit, so that the rounding to a double goes right. */
static quad fma_q(double x, double y, double z) {
    quad p = (quad)x * (quad)y, s = p + (quad)z, t = s - p, lost = (p - (s - t)) + ((quad)z - t);
    if (finiteq(s) && lost != 0) {
        unsigned __int128 b;
        memcpy(&b, &s, sizeof b);
        if (!(b & 1)) s = nextafterq(s, (lost > 0) ? HUGE_VALQ : -HUGE_VALQ);
    }
    return s;
}
static quad exp2_q(quad x) { return powq(2, x); }
static quad exp10_q(quad x) { return powq(10, x); }
static quad sinpi_q(quad x) {
    if (!finiteq(x)) return nanq("");
    if (truncq(x) == x) return copysignq(0, x);
    x = remainderq(x, 2);
    if (fabsq(x) > 0.5Q) x = copysignq(1, x) - x;
    return sinq(M_PIq * x);
}
static quad cospi_q(quad x) { return sinpi_q(0.5Q - fabsq(remainderq(x, 2))); }
static quad sigmoid_q(quad x) { return 1 / (1 + expq(-x)); }
static quad logit_q(quad x) { return logq(x) - log1pq(-x); }
static quad softplus_q(quad x) { return log1pq(expq(x)); }
static quad cdf_q(quad x) { return erfcq(-x * M_SQRT1_2q) / 2; }

/* name, exact, from, to, allowed, allowed for the float one */
#define ONE(X)                                                                                                          \
    X(exp, expq, -745, 710, 0.52, 0.51) X(exp2, exp2_q, -1075, 1024, 0.52, 0.51) X(exp10, exp10_q, -323, 308.3, 0.52, 0.51) \
    X(expm1, expm1q, -50, 709.7, 0.58, 0.51) X(ln, logq, 0.999999, 1.000001, 0.52, 0.51) X(log10, log10q, 0.999999, 1.000001, 0.52, 0.51) X(ln, logq, 1e-308, 1e308, 0.51, 0.51) X(ln, logq, 0.9, 1.1, 0.51, 0.51)     \
    X(log2, log2q, 1e-308, 1e308, 0.52, 0.51) X(log2, log2q, 0.9, 1.1, 0.52, 0.51)                                       \
    X(log10, log10q, 1e-308, 1e308, 0.52, 0.51) X(log10, log10q, 0.9, 1.1, 0.52, 0.51)                                   \
    X(log1p, log1pq, -0.999999, 1e10, 0.52, 0.51) X(log1p, log1pq, -0.02, 0.02, 0.52, 0.51)                              \
    X(cbrt, cbrtq, -1e300, 1e300, 0.51, 0.51) X(cbrt, cbrtq, -10, 10, 0.51, 0.51)                                        \
    X(sin, sinq, -100, 100, 0.9, 0.51) X(sin, sinq, -1e300, 1e300, 0.9, 0.51) X(cos, cosq, -100, 100, 0.9, 0.51)         \
    X(cos, cosq, -1e300, 1e300, 0.9, 0.51) X(tan, tanq, -100, 100, 1.15, 0.51) X(tan, tanq, -1e300, 1e300, 1.15, 0.51)         \
    X(sinpi, sinpi_q, -1000, 1000, 0.85, 0.51) X(cospi, cospi_q, -1000, 1000, 0.85, 0.51)                                \
    X(asin, asinq, -1, 1, 0.65, 0.51) X(acos, acosq, -1, 1, 0.65, 0.51) X(atan, atanq, -1e6, 1e6, 0.65, 0.51) X(atan, atanq, -5, 5, 0.65, 0.51)            \
    X(sinh, sinhq, -710.4, 710.4, 0.56, 0.51) X(cosh, coshq, -710.4, 710.4, 0.56, 0.51) X(tanh, tanhq, -21, 21, 0.56, 0.51) \
    X(sinh, sinhq, -1, 1, 0.56, 0.51) X(tanh, tanhq, -1, 1, 0.56, 0.51)                                                  \
    X(asinh, asinhq, -1e300, 1e300, 0.56, 0.51) X(asinh, asinhq, -1, 1, 0.56, 0.51) X(acosh, acoshq, 1, 1e300, 0.56, 0.51) \
    X(acosh, acoshq, 1, 1.1, 0.56, 0.51) X(atanh, atanhq, -1, 1, 0.56, 0.51)                                             \
    X(erf, erfq, -6.5, 6.5, 0.7, 0.51) X(erfc, erfcq, -6.5, 26.5, 0.8, 0.51)                                             \
    X(tgamma, tgammaq, 1e-300, 171.6, 1, 0.51) X(tgamma, tgammaq, -170, 0, 4, 0.51) X(lgamma, lgammaq, 1e-300, 1e300, 3, 0.51) \
    X(lgamma, lgammaq, 0.5, 4, 3, 0.51)
#define TWO(X)                                                                                                         \
    X(pow, powq, 1e-300, 1e300, -1, 1, 0.52, 0.51) X(pow, powq, 0.01, 100, -100, 100, 0.52, 0.51)                       \
    X(pow, powq, 0.999, 1.001, -1e5, 1e5, 0.52, 0.51) X(pow, powq, 0.99999999, 1.00000001, -1e9, 1e9, 0.52, 0.51) X(atan2, atan2q, -10, 10, -10, 10, 0.65, 0.51)                    \
    X(atan2, atan2q, -1e300, 1e300, -1e300, 1e300, 0.65, 0.51) X(hypot, hypotq, -1e300, 1e300, -1e300, 1e300, 1.2, 0.51) \
    X(hypot, hypotq, -10, 10, -10, 10, 1.2, 0.51) X(fmod, fmodq, -1e3, 1e3, -10, 10, 0, 0)                              \
    X(fmod, fmodq, -1e300, 1e300, 1e-300, 1e300, 0, 0) X(remainder, remainderq, -1e3, 1e3, -10, 10, 0, 0)               \
    X(remainder, remainderq, -1e300, 1e300, 1e-300, 1e300, 0, 0)

/* Numbers where functions tend to go wrong */
static const double ODD[] = {0.0, -0.0, 1, -1, 2, -2, 3, -3, 0.5, -0.5, 1.5, -1.5, 2.5, -2.5, 0.25, -0.25, 4, 10, 16, 17, 20, 22, -20, -22, 0.1, -0.1,
                             0x1p-1074, -0x1p-1074, 0x1p-1022, -0x1p-1022, 0x1.8p-1060, 0x1p-600, -0x1p-600, 0x1p-200, 0x1p-60, 0x1p-54, 0x1p-53, -0x1p-53, 0x1p-30,
                             0x1p-27, 0x1p-20, 0x1.fffffffffffffp-1, 0x1.0000000000001p0, -0x1.fffffffffffffp-1, 0x1.6p-1, 0x1.6p0, 0x1.fffffffffffffp-2,
                             0x1p31, 0x1p32, -0x1p31, 0x1p52, 0x1p53, 0x1p52 + 1, -0x1p53, 4503599627370495.5, 0x1p60, 0x1p62, 0x1p63, 0x1p64, -0x1p63, 0x1p100, 0x1p200, -0x1p600, 0x1p1000, 0x1.fffffffffffffp1023, -0x1.fffffffffffffp1023,
                             700, 709, 709.5, 709.782712893384, 709.79, 710, 710.5, 711, -700, -708, -708.5, -709, -740, -745, -745.2, -746, 1023, 1024, -1022, -1023, -1074, -1075, -1076, 308, 309, -308, -323, -324,
                             26.5, 27, 27.3, 28, 170, 171, 171.7, 172, -170.5, -171.5, -178.5, -182.5, -183.5, 5.9, 6, -6, 15.99, 40, -40,
                             1.5707963267948966, 3.141592653589793, 6.283185307179586, 5319372648326541.0, 6381956970095103 * 0x1p797, 1e6, 1e22,
                             __builtin_inf(), -__builtin_inf(), __builtin_nan("")};
enum { ODDS = sizeof ODD / sizeof *ODD };

static bool same_bits(double a, double b) { return (a != a && b != b) || ck_bits_(a) == ck_bits_(b); }
static bool same_bitsf(float a, float b) { return (a != a && b != b) || ck_bitsf_(a) == ck_bitsf_(b); }

static uint64_t mark; /* of every result so far */
static double note(double x) {
    mark = (mark ^ (x != x ? 1 : ck_bits_(x))) * 0x9e3779b97f4a7c15u;
    mark ^= mark >> 29;
    return x;
}

static int cmp_double(const void *a, const void *b) { return ck_sign(*(const double *)a - *(const double *)b); }

CTEST_SUITE("ckmath") {
    CTEST("every function is as exact as ckmath.h says") {
        bool ok = true;
        int n = 6000;
        rnd = ck_rand_seed(1);
#define X(N, q, lo, hi, limit, limitf) ok &= within(#N, worst1(ck_##N, q, lo, hi, n), limit);
        ONE(X)
#undef X
#define X(N, q, lo, hi, lo2, hi2, limit, limitf) ok &= within(#N, worst2(ck_##N, q, lo, hi, lo2, hi2, n), limit);
        TWO(X)
#undef X
        CHECK(ok);
    }
    CTEST("and for floats") {
        bool ok = true;
        int n = 6000;
        rnd = ck_rand_seed(2);
#define F(v) ((v) > 3e38 ? 3e38 : (v) < -3e38 ? -3e38 : (v))
#define X(N, q, lo, hi, limit, limitf) ok &= within(#N "f", worst1f(ck_##N##f, q, F(lo), F(hi), n), limitf);
        ONE(X)
#undef X
#define X(N, q, lo, hi, lo2, hi2, limit, limitf) ok &= within(#N "f", worst2f(ck_##N##f, q, F(lo), F(hi), F(lo2), F(hi2), n), limitf);
        TWO(X)
#undef X
        CHECK(ok);
    }
    CTEST("the edges: 0, -0, infinity, not a number, the largest and the smallest") {
        bool ok = true;
#define X(N, q, lo, hi, limit, limitf)                                                                          \
    for (int i = 0; i < ODDS; i++) {                                                                            \
        double x = ODD[i], v = ck_##N(x), r = (double)q((quad)x);                                               \
        float y = (float)x, vf = ck_##N##f(y), rf = (float)q((quad)y);                                          \
        bool zero = (r == 0 && !signbit(v) != !signbit(r)) || (rf == 0 && !signbit(vf) != !signbit(rf));        \
        if ((off(v, q((quad)x)) > 4 && !(x < 0 && q == lgammaq)) || offf(vf, q((quad)y)) > 0.51 || zero)                                      \
            ok = false, printf("  " #N "(%g) = %.17g, should be %.17g; float %.9g, should be %.9g\n", x, v, r, (double)vf, (double)rf); \
    }
        ONE(X)
#undef X
#define X(N, q, lo, hi, lo2, hi2, limit, limitf)                                                                \
    for (int i = 0; i < ODDS; i++)                                                                              \
        for (int j = 0; j < ODDS; j++) {                                                                        \
            double x = ODD[i], y = ODD[j], v = ck_##N(x, y), r = (double)q((quad)x, (quad)y);                   \
            float a = (float)x, b = (float)y, vf = ck_##N##f(a, b), rf = (float)q((quad)a, (quad)b);            \
            bool zero = (r == 0 && !signbit(v) != !signbit(r)) || (rf == 0 && !signbit(vf) != !signbit(rf));    \
            if (off(v, q((quad)x, (quad)y)) > 2 || offf(vf, q((quad)a, (quad)b)) > 0.51 || zero)                \
                ok = false, printf("  " #N "(%g, %g) = %.17g, should be %.17g; float %.9g, should be %.9g\n", x, y, v, r, (double)vf, (double)rf); \
        }
        TWO(X)
#undef X
        CHECK(ok);
    }
    CTEST("round answers are exactly right") {
        bool ok = true;
        double ten = 1;
        for (int i = 0; i <= 22; i++, ten *= 10) ok &= ck_exp10(i) == ten && ck_log10(ten) == i && ck_pow(10, i) == ten;
        for (int i = -1074; i < 1024; i++) ok &= ck_exp2(i) == ldexp(1, i) && ck_log2(ldexp(1, i)) == i;
        for (int i = 1; i < 2000; i++) ok &= ck_cbrt((double)i * i * i) == i && ck_pow(i, 3) == (double)i * i * i && ck_hypot(3.0 * i, 4.0 * i) == 5.0 * i;
        for (int i = -50; i < 50; i++) ok &= ck_sinpi(i + 0.5) == (i % 2 ? -1 : 1) && ck_sinpi(i) == 0 && ck_cospi(i) == (i % 2 ? -1 : 1) && ck_cospi(i + 0.5) == 0;
        double f = 1;
        for (int i = 1; i < 23; f *= i, i++) ok &= ck_tgamma(i) == f;
        CHECK(ok);
        CHECK(ck_exp(0) == 1 && ck_ln(1) == 0 && ck_lgamma(1) == 0 && ck_lgamma(2) == 0 && ck_atan2(0, -1) == CK_PI && ck_atan(1) == CK_PI / 4 && ck_acos(-1) == CK_PI);
    }
    CTEST("the same answers on every PC and with every compiler") {
        /* Run with another compiler or -march, this must not change. It may when ckmath.c is meant to answer differently. */
        rnd = ck_rand_seed(3);
        mark = 0;
#define X(N, q, lo, hi, limit, limitf) \
    for (int i = 0; i < 500; i++) note(ck_##N(pick(lo, hi, i))), note((double)ck_##N##f((float)pick(lo, hi, i)));
        ONE(X)
#undef X
#define X(N, q, lo, hi, lo2, hi2, limit, limitf)                             \
    for (int i = 0; i < 500; i++) {                                          \
        double a = pick(lo, hi, i), b = pick(lo2, hi2, i);                   \
        note(ck_##N(a, b)), note((double)ck_##N##f((float)a, (float)b));     \
    }
        TWO(X)
#undef X
        double v[999];
        float w[999];
        for (int i = 0; i < 999; i++) v[i] = note(ck_rand_normal(&rnd)), w[i] = (float)v[i];
        note(ck_sum(v, 999)), note(ck_sumf(w, 999)), note(ck_stddev(v, 999)), note(ck_stddevf(w, 999)), note(ck_dot(v, v, 999)), note((double)ck_dotf(w, w, 999));
        for (int i = 0; i < 999; i++) note(ck_norm_cdf(v[i])), note(ck_sigmoid(v[i])), note(ck_softplus(v[i]));
        if (mark != 0x78e7fcdcbc58cac6) printf("  mark: 0x%016llx\n", (unsigned long long)mark);
        CHECK(mark == 0x78e7fcdcbc58cac6);
    }
    CTEST("sin, cos and tan right next to a multiple of pi/2") {
        bool ok = true;
        for (int i = 0; i < 20000; i++) { /* there most digits of x cancel out, and what is left has to be right */
            quad k = floorq((quad)ck_exp2(ck_rand_between(&rnd, 0, i % 3 ? 21 : 900)));
            double x = (double)(k * M_PI_2q);
            for (int j = (int)ck_rand_below(&rnd, 3); j; j--) x = ck_nextafter(x, 1e300);
            if (i % 5 == 0) x += 0x1p-9; /* a little further away */
            ok &= off(ck_sin(x), sinq((quad)x)) < 0.9 && off(ck_cos(x), cosq((quad)x)) < 0.9 && off(ck_tan(x), tanq((quad)x)) < 1.15;
            ok &= offf(ck_sinf((float)x), sinq((quad)(float)x)) < 0.51 && offf(ck_cosf((float)x), cosq((quad)(float)x)) < 0.51 && offf(ck_tanf((float)x), tanq((quad)(float)x)) < 0.51;
        }
        CHECK(ok);
    }
    CTEST("sincos gives what sin and cos give") {
        bool ok = true;
        for (int i = 0; i < 3000 + ODDS; i++) {
            double x = i < ODDS ? ODD[i] : pick(-1e9, 1e9, i), s, c;
            float sf, cf;
            ck_sincos(x, &s, &c), ck_sincosf((float)x, &sf, &cf);
            ok &= same_bits(s, ck_sin(x)) && same_bits(c, ck_cos(x)) && same_bitsf(sf, ck_sinf((float)x)) && same_bitsf(cf, ck_cosf((float)x));
        }
        CHECK(ok);
    }
    CTEST("the short ones give what C's own give") {
        bool ok = true;
        for (int i = 0; i < 40000 + ODDS; i++) {
            double x = i < ODDS ? ODD[i] : pick(-1e17, 1e17, i);
            if (i > ODDS && i % 3 == 0) x = ck_rint(2 * ck_rand_between(&rnd, -999, 999)) / 2; /* halves */
            float f = (float)x, wf, wf2;
            double w, w2;
            int e = 0, e2 = 0;
#define SAME(name)                                                                                                      \
    if ((!same_bits(ck_##name(x), name(x)) && x != 0.49999999999999994) || !same_bitsf(ck_##name##f(f), name##f(f)))                                  \
        ok = false, printf("  " #name "(%.17g) = %.17g, %.9g\n", x, ck_##name(x), (double)ck_##name##f(f));
            SAME(fabs) SAME(trunc) SAME(floor) SAME(ceil) SAME(rint) SAME(nearbyint) SAME(round) SAME(logb)
#undef SAME
            /* with the exact root: gcc 13's own sqrt is off in builds without optimizing */
            ok &= same_bits(ck_sqrt(x), (double)sqrtq((quad)x)) && same_bitsf(ck_sqrtf(f), (float)sqrtq((quad)f));
            ok &= same_bits(ck_frexp(x, &e), frexp(x, &e2)) && (e == e2 || !__builtin_isfinite(x));
            ok &= same_bitsf(ck_frexpf(f, &e), frexpf(f, &e2)) && (e == e2 || !__builtin_isfinite(f));
            /* the part after the point has the sign of x, also when it is 0: gcc 13's own has that wrong */
            ok &= same_bits(ck_modf(x, &w), copysign(modf(x, &w2), x)) && same_bits(w, w2);
            ok &= same_bitsf(ck_modff(f, &wf), copysignf(modff(f, &wf2), f)) && same_bitsf(wf, wf2);
            ok &= ck_ilogb(x) == ilogb(x) && ck_ilogbf(f) == ilogbf(f);
            if (ck_fabs(x) < 0x1p62 && x != 0.49999999999999994) ok &= ck_lround(x) == llround(x) && ck_lrint(x) == llrint(x) && ck_lroundf(f) == llroundf(f) && ck_lrintf(f) == llrintf(f);
            for (int k = 0; k < 4; k++) {
                int n = k == 0 ? (int)ck_rand_below(&rnd, 2200) - 1100 : k == 1 ? -1022 : k == 2 ? 1024 : -126;
                ok &= same_bits(ck_ldexp(x, n), ldexp(x, n)) && same_bitsf(ck_ldexpf(f, n), ldexpf(f, n));
            }
            double y = ODD[(size_t)ck_rand_below(&rnd, ODDS)];
            ok &= same_bits(ck_fdim(x, y), x <= y ? 0 : x - y) && same_bits(ck_copysign(x, y), copysign(x, y)) && same_bits(ck_nextafter(x, y), nextafter(x, y));
            ok &= same_bitsf(ck_nextafterf(f, (float)y), nextafterf(f, (float)y));
            ok &= (x != x && y != y) || (ck_fmin(x, y) == fmin(x, y) && ck_fmax(x, y) == fmax(x, y) && ck_fminf(f, (float)y) == fminf(f, (float)y) && ck_fmaxf(f, (float)y) == fmaxf(f, (float)y));
        }
        CHECK(ok);
        CHECK(ck_round(0.49999999999999994) == 0 && ck_round(2.5) == 3 && ck_round(-2.5) == -3 && ck_rint(2.5) == 2 && ck_lround(5e9) == 5000000000);
    }
    CTEST("fma rounds once") {
        int wrong = 0;
        for (int i = 0; i < 200000 + ODDS * ODDS * 12; i++) {
            double x, y, z;
            if (i < ODDS * ODDS * 12) x = ODD[i % ODDS], y = ODD[i / ODDS % ODDS], z = ODD[(size_t)ck_rand_below(&rnd, ODDS)];
            else {
                int big = i % 3 == 0 ? 600 : 20;
                x = ck_ldexp(ck_rand_between(&rnd, -2, 2), (int)ck_rand_below(&rnd, (uint64_t)big) - big / 2 - (i % 12 == 0 ? 250 : 0));
                y = ck_ldexp(ck_rand_between(&rnd, -2, 2), (int)ck_rand_below(&rnd, (uint64_t)big) - big / 2 - (i % 12 == 0 ? 250 : 0));
                z = i % 2 ? -x * y * (1 + (double)(i % 5) * 0x1p-52) : ck_ldexp(ck_rand_between(&rnd, -2, 2), (int)ck_rand_below(&rnd, 1100) - 900);
                if (i % 12 == 0) x = ck_ldexp(x, -300), z = i % 24 ? z : 0x1p-1074 * (double)(i % 7);
            }
            double v = ck_fma(x, y, z), r = (double)fma_q(x, y, z);
            float vf = ck_fmaf((float)x, (float)y, (float)z), rf = (float)fma_q((double)(float)x, (double)(float)y, (double)(float)z);
            if (!same_bits(v, r) || !same_bitsf(vf, rf))
                if (wrong++ < 5) printf("  fma(%a, %a, %a) = %a, should be %a; float %a, %a\n", x, y, z, v, r, (double)vf, (double)rf);
        }
        CHECK(wrong == 0);
    }
    CTEST("lerp, clamp, remap, steps") {
        bool ok = true;
        for (int i = 0; i < 5000; i++) {
            double a = pick(-1e9, 1e9, i), b = pick(-1e9, 1e9, i), t = ck_rand_01(&rnd), v = ck_lerp(a, b, t);
            ok &= ck_lerp(a, b, 0) == a && ck_lerp(a, b, 1) == b && ck_lerp(a, a, t) == a && v >= ck_fmin(a, b) && v <= ck_fmax(a, b);
            ok &= ck_lerpf((float)a, (float)b, 1) == (float)b;
        }
        CHECK(ok);
        CHECK(ck_lerp(10, 20, 0.5) == 15 && ck_lerp(10, 20, 2) == 30 && ck_unlerp(10, 20, 15) == 0.5 && ck_unlerp(5, 5, 5) == 0);
        CHECK(ck_remap(5, 0, 10, 100, 200) == 150 && ck_clamp(5, 0, 3) == 3 && ck_clamp(-5, 0, 3) == 0 && ck_clamp01(2) == 1 && ck_clamp01(-2) == 0);
        CHECK(ck_smoothstep(0, 10, 5) == 0.5 && ck_smoothstep(0, 10, -1) == 0 && ck_smoothstep(0, 10, 11) == 1 && ck_smootherstep(0, 1, 0.5) == 0.5);
        CHECK(ck_smoothstep(0, 1, 0.25) == 0.15625 && ck_smootherstep(0, 1, 0.25) == 0.103515625);
        CHECK(ck_approach(0, 10, 3) == 3 && ck_approach(9, 10, 3) == 10 && ck_approach(0, -10, 3) == -3 && ck_approach(-9, -10, 3) == -10);
        CHECK(ck_round_to(7.3, 0.5) == 7.5 && ck_round_to(-7, 5) == -5 && ck_round_to(7.3, 0) == 7.3 && ck_sign(-3) == -1 && ck_sign(0) == 0 && ck_sign(2) == 1);
        CHECK(ck_near(0.1 + 0.2, 0.3, 1e-15) && !ck_near(1, 1.1, 0.05) && ck_near(0, 0, 0) && !ck_near(1, NAN, 1));
    }
    CTEST("damp goes as far in many frames as in one") {
        double x = 0;
        for (int i = 0; i < 100; i++) x = ck_damp(x, 8, 0.1, 0.003);
        CHECK(ck_near(x, 7, 1e-12) && ck_near(ck_damp(0, 8, 0.1, 0.3), 7, 1e-12) && ck_damp(0, 8, 0, 0.1) == 8);
    }
    CTEST("wrap and angles") {
        bool ok = true;
        for (int i = 0; i < 20000; i++) {
            double lo = ck_rand_between(&rnd, -100, 100), hi = lo + ck_rand_between(&rnd, 1e-3, 100), w = ck_wrap(pick(-1e6, 1e6, i), lo, hi);
            float f = ck_wrapf((float)pick(-1e6, 1e6, i), (float)lo, (float)hi);
            ok &= w >= lo && w < hi && f >= (float)lo && f < (float)hi;
        }
        CHECK(ok && ck_wrap(-1e-20, 0, 360) == 0);
        CHECK(ck_wrap(-1, 0, 360) == 359 && ck_wrap(360, 0, 360) == 0 && ck_wrap(725, 0, 360) == 5 && ck_wrap(5, 5, 5) == 5);
        CHECK(ck_near(ck_angle(ck_rad(350), ck_rad(10)), ck_rad(20), 1e-12) && ck_near(ck_deg(ck_lerp_angle(ck_rad(350), ck_rad(10), 0.5)), 360, 1e-12));
        CHECK(ck_rad(180) == CK_PI && ck_deg(CK_PI) == 180);
    }
    CTEST("chances") {
        bool ok = within("sigmoid", worst1(ck_sigmoid, sigmoid_q, -700, 50, 6000), 2) & within("softplus", worst1(ck_softplus, softplus_q, -700, 700, 6000), 2);
        ok &= within("logit", worst1(ck_logit, logit_q, 1e-300, 1, 6000), 4) & within("norm_cdf", worst1(ck_norm_cdf, cdf_q, -37, 9, 6000), 2.5);
        CHECK(ok && ck_sigmoid(0) == 0.5 && ck_norm_cdf(0) == 0.5 && ck_near(ck_norm_cdf(1.96), 0.9750021048517795, 1e-15) && ck_logit(0.5) == 0 && ck_softplus(1000) == 1000);
        CHECK(ck_sigmoid(NAN) != ck_sigmoid(NAN) && ck_norm_cdf(-INFINITY) == 0 && ck_norm_cdf(INFINITY) == 1 && ck_sigmoid(-INFINITY) == 0 && ck_logit(0) == -INFINITY && ck_logit(1) == INFINITY);
    }
    CTEST("whole numbers") {
        CHECK(ck_div(-1, 7) == -1 && ck_div(-7, 7) == -1 && ck_div(13, 7) == 1 && ck_mod(-1, 7) == 6 && ck_mod(-7, 7) == 0 && ck_mod(8, 7) == 1 && ck_div_up(14, 7) == 2 && ck_div_up(15, 7) == 3);
        CHECK(ck_is_pow2(1) && ck_is_pow2((uint64_t)1 << 63) && !ck_is_pow2(0) && !ck_is_pow2(6) && ck_ilog2(1) == 0 && ck_ilog2(1023) == 9 && ck_ilog2(0) == -1);
        CHECK(ck_next_pow2(0) == 1 && ck_next_pow2(5) == 8 && ck_next_pow2(8) == 8 && ck_next_pow2((uint64_t)1 << 63) == (uint64_t)1 << 63 && ck_next_pow2(UINT64_MAX) == 0);
        bool ok = ck_isqrt(UINT64_MAX) == 4294967295 && ck_isqrt(0) == 0;
        for (int i = 0; i < 20000; i++) {
            uint64_t x = ck_rand_next(&rnd) >> (i % 64), r = ck_isqrt(x), q = x >> 32;
            ok &= r * r <= x && (r == 4294967295 || (r + 1) * (r + 1) > x);
            ok &= ck_isqrt(q * q) == q && (!q || ck_isqrt(q * q - 1) == q - 1);
            uint64_t a = ck_rand_below(&rnd, 5000), b = ck_rand_below(&rnd, 5000), g = a, h = b;
            while (h) {
                uint64_t t = g % h;
                g = h, h = t;
            }
            ok &= ck_gcd(a, b) == g;
        }
        CHECK(ok && ck_gcd(0, 5) == 5 && ck_gcd(5, 0) == 5 && ck_gcd(0, 0) == 0);
        int64_t p = 7;
        CHECK(ck_ipow(3, 4, &p) && p == 81 && ck_ipow(5, 0, &p) && p == 1 && ck_ipow(-2, 63, &p) && p == INT64_MIN && !ck_ipow(2, 63, &p) && p == INT64_MIN && ck_ipow(10, 18, &p) && ck_ipow(1, 4000000000u, &p) && p == 1);
        CHECK(ck_imin(3, -4) == -4 && ck_imax(3, -4) == 3 && ck_iclamp(9, 0, 5) == 5 && ck_iclamp(-9, 0, 5) == 0);
    }
    CTEST("sums and averages") {
        enum { N = 1000003 };
        double *v = malloc(N * sizeof *v);
        float *f = malloc(N * sizeof *f);
        for (int i = 0; i < N; i++) v[i] = 0.1, f[i] = 0.5f;
        CHECK(ck_sum(v, 1000000) == 100000 && ck_mean(v, N) == 0.1 && ck_sumf(f, N) == N * 0.5 && ck_meanf(f, N) == 0.5 && ck_stddev(v, N) < 1e-15);
        double hard[] = {1e16, 1, -1e16, 1, 1e100, 3, -1e100};
        CHECK(ck_sum(hard, 4) == 2 && ck_sum(hard, 0) == 0 && isnan(ck_mean(hard, 0)) && isnan(ck_meanf(NULL, 0)) && isnan(ck_stddev(hard, 0)));
        double inf[] = {1, INFINITY, 2, 3, 4, 5};
        CHECK(ck_sum(inf, 6) == INFINITY && ck_sum(inf, 1) == 1);
        bool ok = true;
        for (size_t n = 1; n < 70; n++) { /* every way the last few can be left over */
            quad sum = 0, sq = 0, dot = 0;
            for (size_t i = 0; i < n; i++) v[i] = ck_rand_between(&rnd, -5, 9), f[i] = (float)v[i], sum += (quad)v[i];
            for (size_t i = 0; i < n; i++) dot += (quad)v[i] * (quad)v[n - 1], sq += ((quad)v[i] - sum / (quad)n) * ((quad)v[i] - sum / (quad)n);
            double same[70], at_sd = (double)sqrtq(sq / (quad)n), lo, hi, lo2 = v[0], hi2 = v[0];
            float fsame[70], flo, fhi;
            for (size_t i = 0; i < n; i++) same[i] = v[n - 1], fsame[i] = f[n - 1], lo2 = ck_fmin(lo2, v[i]), hi2 = ck_fmax(hi2, v[i]);
            if (off(ck_sum(v, n), sum) > 0.51) printf("  sum of %zu: %a, should be %a\n", n, ck_sum(v, n), (double)sum);
            ok &= off(ck_sum(v, n), sum) <= 0.51 && ck_fabs(ck_stddev(v, n) - at_sd) < 1e-14 && ck_fabs(ck_stddevf(f, n) - at_sd) < 1e-6;
            ok &= ck_fabs(ck_dot(v, same, n) - (double)dot) < 1e-12 && ck_fabsf(ck_dotf(f, fsame, n) - (float)dot) < 1e-2f && ck_fabs(ck_sumf(f, n) - (double)sum) < 1e-5;
            ok &= ck_range(v, n, &lo, &hi) && lo == lo2 && hi == hi2 && ck_rangef(f, n, &flo, &fhi) && flo == (float)lo2 && fhi == (float)hi2;
        }
        CHECK(ok);
        double some[] = {NAN, 3, NAN, -2, 7, NAN}, lo = 9, hi = 9;
        CHECK(ck_range(some, 6, &lo, &hi) && lo == -2 && hi == 7 && !ck_range(some, 1, &lo, &hi) && !ck_range(some, 0, &lo, &hi) && lo == -2);
        free(v), free(f);
    }
    CTEST("ck_dotf is the same with 4 and with 8 numbers at a time") {
        extern float ck_dotf_by4_(const float *a, const float *b, size_t n);
        float a[600], b[600];
        bool ok = true;
        for (int round = 0; round < 20000; round++) {
            size_t n = (size_t)ck_rand_below(&rnd, 590), at = (size_t)ck_rand_below(&rnd, 9);
            for (size_t i = 0; i < n + at; i++) a[i] = (float)ck_rand_normal(&rnd), b[i] = (float)ck_rand_normal(&rnd);
            float four = ck_dotf_by4_(a + at, b + at, n), eight = ck_dotf(a + at, b + at, n);
            ok &= ck_bitsf_(four) == ck_bitsf_(eight);
        }
        CHECK(ok && ck_dotf(NULL, NULL, 0) == 0);
        a[0] = INFINITY, b[0] = 1;
        CHECK(isinf(ck_dotf(a, b, 100)));
    }
    CTEST("bytes of a color") {
        CHECK(ck_to_byte(0) == 0 && ck_to_byte(-0.0) == 0 && ck_to_byte(-3) == 0 && ck_to_byte(255) == 255 && ck_to_byte(254.4) == 254 && ck_to_byte(254.6) == 255);
        CHECK(ck_to_byte(256) == 255 && ck_to_byte(1e300) == 255 && ck_to_byte(-1e300) == 0 && ck_to_byte(INFINITY) == 255 && ck_to_byte(-INFINITY) == 0 && ck_to_byte(NAN) == 0);
        CHECK(ck_to_byte(0.5) == 0 && ck_to_byte(1.5) == 2 && ck_to_byte(2.5) == 2);
        static const float odd[] = {NAN, INFINITY, -INFINITY, -1, 0.5f, 1.5f, 254.5f, 255.5f, 1e30f, -1e30f, 3e9f, 127.4999f};
        float x[200];
        uint8_t row[202];
        bool ok = true;
        for (int round = 0; round < 2000; round++) {
            size_t n = (size_t)ck_rand_below(&rnd, 190);
            for (size_t i = 0; i < n; i++) x[i] = ck_rand_below(&rnd, 4) ? (float)ck_rand_between(&rnd, -40, 300) : odd[ck_rand_below(&rnd, 12)];
            memset(row, 77, sizeof row);
            ck_to_bytesf(x, row + 1, n);
            for (size_t i = 0; i < n; i++) ok &= row[i + 1] == ck_to_bytef(x[i]) && row[i + 1] == ck_to_byte((double)x[i]);
            ok &= row[0] == 77 && row[n + 1] == 77; /* nothing outside the row */
        }
        CHECK(ok);
    }
    CTEST("median") {
        bool ok = true;
        double v[400], s[400];
        for (int round = 0; round < 3000; round++) {
            size_t n = 1 + (size_t)ck_rand_below(&rnd, round < 1500 ? 12 : 400);
            for (size_t i = 0; i < n; i++) v[i] = round % 3 == 0 ? (double)ck_rand_below(&rnd, 4) : round % 3 == 1 ? (double)i : ck_rand_normal(&rnd);
            memcpy(s, v, n * sizeof *v);
            qsort(s, n, sizeof *s, cmp_double);
            double m = n % 2 ? s[n / 2] : 0.5 * s[n / 2 - 1] + 0.5 * s[n / 2];
            ok &= ck_near(ck_median(v, n), m, 1e-15);
            double p = ck_rand_below(&rnd, 101), at = p / 100 * (double)(n - 1);
            size_t k = (size_t)at;
            double want = k + 1 < n ? s[k] + (s[k + 1] - s[k]) * (at - (double)k) : s[n - 1];
            ok &= fabs(ck_percentile(v, n, p) - want) <= 1e-13 * (1 + fabs(want));
            ok &= ck_percentile(v, n, 0) == s[0] && ck_percentile(v, n, 100) == s[n - 1];
        }
        double nan[] = {1, NAN, 2}, large[] = {1e308, 1.5e308};
        CHECK(ok && isnan(ck_median(v, 0)) && ck_median(nan, 3) != ck_median(nan, 3) && ck_median(large, 2) == 1.25e308);
        double t[] = {40, 10, 30, 20}; /* what numpy.percentile gives for them */
        CHECK_NEAR(ck_percentile(t, 4, 95), 38.5, 1e-12);
        CHECK_NEAR(ck_percentile(t, 4, 50), 25, 1e-12);
        CHECK(ck_percentile(t, 4, -5) == 10 && ck_percentile(t, 4, 200) == 40 && t[0] == 40);
        CHECK(isnan(ck_percentile(t, 0, 50)) && isnan(ck_percentile(t, 4, NAN)) && isnan(ck_percentile(nan, 3, 50)));
        double inf[] = {1, INFINITY, INFINITY};
        CHECK(ck_percentile(inf, 3, 90) == INFINITY && ck_percentile(large, 2, 50) == 1.25e308);
    }
    CTEST("going up and down together") {
        const double x[] = {1, 2, 3, 4, 5}, up[] = {2, 4, 6, 8, 10}, down[] = {9, 7, 5, 3, 1}, bent[] = {1, 4, 9, 16, 1000}, flat[] = {3, 3, 3, 3, 3};
        const double mixed[] = {2, 1, 4, 3, 5}, ties[] = {1, 1, 2, 2, 3}, tied_y[] = {5, 5, 7, 7, 9};
        CHECK_NEAR(ck_corr(x, up, 5), 1, 1e-15);
        CHECK_NEAR(ck_corr(x, down, 5), -1, 1e-15);
        CHECK(ck_corr(x, bent, 5) < 0.8 && ck_corr(x, bent, 5) > 0.5);
        CHECK_NEAR(ck_rank_corr(x, bent, 5), 1, 1e-15); /* always larger, however bent */
        CHECK_NEAR(ck_rank_corr(x, down, 5), -1, 1e-15);
        CHECK_NEAR(ck_rank_corr(x, mixed, 5), 0.8, 1e-15);
        CHECK_NEAR(ck_rank_corr(ties, tied_y, 5), 1, 1e-15);
        CHECK_NEAR(ck_rank_corr(x, ties, 5), 0.9486832980505138, 1e-15); /* 9 / sqrt(90), with 1.5 1.5 3.5 3.5 5 as the ranks */
        CHECK(isnan(ck_corr(x, flat, 5)) && isnan(ck_rank_corr(flat, x, 5)) && isnan(ck_corr(x, up, 1)) && isnan(ck_rank_corr(x, up, 0)));
        const double hole[] = {1, NAN, 3, 4, 5};
        CHECK(isnan(ck_corr(x, hole, 5)) && isnan(ck_rank_corr(x, hole, 5)));
        CHECK_NEAR(ck_corr(x, up, 2), 1, 1e-15);
    }
    CTEST("a random order, and a few of many") {
        ck_rand r = ck_rand_seed(5), again = ck_rand_seed(5);
        size_t a[1000], b[1000], seen[1000] = {0};
        ck_rand_order(&r, a, 1000), ck_rand_order(&again, b, 1000);
        CHECK(!memcmp(a, b, sizeof a));
        int moved = 0;
        for (int i = 0; i < 1000; i++) seen[a[i]]++, moved += a[i] != (size_t)i;
        int once = 0;
        for (int i = 0; i < 1000; i++) once += seen[i] == 1;
        CHECK_EQ_INT(once, 1000);
        CHECK(moved > 900);
        ck_rand_order(&r, a, 0);
        const size_t ns[] = {10, 10, 1000, 1000, 5, 0}, ks[] = {3, 10, 7, 900, 9, 4};
        for (int t = 0; t < 6; t++) {
            size_t got = ck_rand_some(&r, ns[t], ks[t], a), want = ks[t] < ns[t] ? ks[t] : ns[t];
            CHECK_EQ_INT((int)got, (int)want);
            int bad = 0;
            for (size_t i = 0; i < got; i++) {
                bad += a[i] >= ns[t];
                for (size_t j = 0; j < i; j++) bad += a[j] == a[i];
            }
            CHECK_EQ_INT(bad, 0);
        }
        int first[10] = {0}; /* each of 10 is the first pick about as often */
        for (int i = 0; i < 20000; i++) ck_rand_some(&r, 10, 2, a), first[a[0]]++;
        for (int i = 0; i < 10; i++) CHECK(first[i] > 1800 && first[i] < 2200);
    }
    CTEST("random numbers") {
        ck_rand a = ck_rand_seed(42), b = ck_rand_seed(42), c = ck_rand_any(), d = ck_rand_any();
        bool ok = true;
        for (int i = 0; i < 100; i++) ok &= ck_rand_next(&a) == ck_rand_next(&b);
        CHECK(ok && memcmp(&c, &d, sizeof c) != 0 && ck_rand_below(&a, 0) == 0 && ck_rand_below(&a, 1) == 0);
        /* the first numbers for state 1, 2, 3, 4 that the authors' own code gives */
        ck_rand known = {{1, 2, 3, 4}};
        CHECK(ck_rand_next(&known) == 41943041 && ck_rand_next(&known) == 58720359 && ck_rand_next(&known) == 3588806011781223);
        enum { N = 600000 };
        int count[6] = {0};
        double sum = 0, sq = 0, u = 0;
        int under = 0;
        for (int i = 0; i < N; i++) {
            count[ck_rand_below(&a, 6)]++;
            double z = ck_rand_normal(&a), x = ck_rand_01(&a), y = ck_rand_between(&a, -3, 5);
            sum += z, sq += z * z, u += x, under += z < -1.96;
            ok &= x >= 0 && x < 1 && y >= -3 && y < 5;
        }
        for (int i = 0; i < 6; i++) ok &= abs(count[i] - N / 6) < 1500;
        CHECK(ok && ck_fabs(sum / N) < 0.006 && ck_fabs(sq / N - 1) < 0.01 && ck_fabs(u / N - 0.5) < 0.002 && abs(under - N / 40) < 700);
        /* 3/4 of 2^64: without drawing again, the low third would come up twice as often */
        uint64_t n = (uint64_t)3 << 62;
        int low = 0;
        for (int i = 0; i < 60000; i++) low += ck_rand_below(&a, n) % 3 == 0;
        CHECK(abs(low - 20000) < 600);
        struct {
            int id;
            char more[90];
        } item[50];
        int first[50] = {0};
        for (int i = 0; i < 50; i++) item[i].id = i, memset(item[i].more, i, sizeof item[i].more);
        for (int round = 0; round < 5000; round++) ck_rand_shuffle(&a, item, 50, sizeof *item), first[item[0].id]++;
        int seen = 0;
        for (int i = 0; i < 50; i++) seen += item[i].id, ok &= item[i].more[0] == item[i].id && item[i].more[89] == item[i].id && first[i] > 50 && first[i] < 160;
        CHECK(ok && seen == 1225);
    }
}

CTEST_MAIN()
