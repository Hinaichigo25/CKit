"""Calculates lib/ckmath_tables.h, the constants ckmath.c works with. Only needed to change them:
    python -I tools/ckmath_tables.py        (needs mpmath: pip install mpmath)
Each table says how far off its polynomial is at most, as a power of two."""
import os
from mpmath import mp, mpf, log, exp, sin, cos, atan, asin, sinh, tanh, asinh, atanh, erf, erfc, gamma, loggamma, pi, sqrt, chebyfit, floor, nint, ldexp, taylor

mp.prec = 400
out = []


def d(x):
    return float(mpf(x))


def h(x):
    s = d(x).hex()
    m, p = s.split('p')
    return (m.rstrip('0').rstrip('.') if '.' in m else m) + 'p' + p


def grid(x, bits):
    """x rounded to a multiple of 2^-bits"""
    return ldexp(nint(ldexp(mpf(x), bits)), -bits)


def top(x, bits):
    """x rounded to that many significant bits"""
    _, e = mp.frexp(x)
    return grid(x, bits - e)


def define(name, x):
    out.append(f'#define {name} {h(x)}')


def table(name, rows, note, cols):
    out.append(f'/* {note} */')
    out.append(f'static const double {name}[{len(rows)}][{cols}] = {{')
    for r in rows:
        assert len(r) == cols, (name, len(r), cols)
        out.append('    {' + ', '.join(h(v) for v in r) + '},')
    out.append('};')


def fit(f, a, b, n):
    """n coefficients, lowest first, and the error as a power of two"""
    c, e = chebyfit(f, [mpf(a), mpf(b)], n, error=True)
    return c[::-1], float(log(abs(e), 2))


def poly(name, f, a, b, n, note):
    mp.prec = 160
    c, e = fit(f, a, b, n)
    mp.prec = 400
    out.append(f'/* {note}: off by at most 2^{e:.0f} */')
    out.append(f'static const double {name}[{n}] = {{' + ', '.join(h(v) for v in c) + '};')


ln2, ln10 = log(mpf(2)), log(mpf(10))

# ---- exp: 2^(i/128), and how far the rounded number is off, as a part of it ----
rows = []
for i in range(128):
    t = mpf(2) ** (mpf(i) / 128)
    rows.append((t, (t - mpf(d(t))) / mpf(d(t))))
table('EXP_T', rows, '2^(i/128), rounding error', 2)
define('LN2', ln2)
define('LN10', ln10)
for name, base in (('E', mpf(1)), ('TEN', ln10)):  # b^x = 2^(k/128) * b^(x - k*STEP)
    step = ln2 / base / 128
    hi = top(step, 34)
    define(f'{name}_INV', 1 / step)
    define(f'{name}_STEP_HI', hi)
    define(f'{name}_STEP_LO', step - hi)

# ---- log: the number z in [0.6875, 1.375) times INV is within 1/128 of 1 ----
rows = {'LN': [], 'LOG2': [], 'LOG10': []}
for i in range(128):
    def edge(j):
        bits = 0x3fe6000000000000 + (j << 45)
        import struct
        return mpf(struct.unpack('<d', struct.pack('<Q', bits))[0])
    a, b = edge(i), edge(i + 1)
    inv = mpf(1) if a <= 1 <= b else grid(2 / (a + b), 9)
    assert max(abs(a * inv - 1), abs(b * inv - 1)) <= mpf(1) / 128
    for n, l in (('LN', mpf(1)), ('LOG2', ln2), ('LOG10', ln10)):
        v = -log(inv) / l
        rows[n].append((inv, grid(v, 41), v - grid(v, 41)))
for n, l in (('LN', mpf(1)), ('LOG2', ln2), ('LOG10', ln10)):
    table(f'{n}_T', rows[n], '1/c with 9 bits after the point, log(c) in two parts', 3)
    k = ln2 / l
    define(f'{n}_K_HI', grid(k, 41))
    define(f'{n}_K_LO', k - grid(k, 41))
    m = top(1 / l, 27)
    define(f'{n}_M_HI', m)
    define(f'{n}_M_LO', 1 / l - m)

# ---- sin, cos, tan ----
half = pi / 2
p1 = top(half, 33)
p2 = top(half - p1, 33)
define('PIO2_INV', 1 / half)
define('PIO2_1', p1)
define('PIO2_2', p2)
define('PIO2_3', half - p1 - p2)
define('PIO2_HI', half)
define('PIO2_LO', half - mpf(d(half)))
define('PI_HI', pi)
define('PI_LO', pi - mpf(d(pi)))
define('ROOT_HALF_HI', sqrt(mpf(1) / 2))
define('ROOT_HALF_LO', sqrt(mpf(1) / 2) - mpf(d(sqrt(mpf(1) / 2))))
mp.prec = 1500
bits = int(floor(ldexp(2 / pi, 1280)))
mp.prec = 400
words = [0, 0] + [(bits >> (1280 - 64 * (i + 1))) & (2**64 - 1) for i in range(20)]
out.append('/* the digits of 2/pi, after 128 zero bits */')
out.append(f'static const uint64_t TWO_OVER_PI[{len(words)}] = {{' + ', '.join(f'0x{w:016x}u' for w in words) + '};')
q = (pi / 4 * mpf('1.0001')) ** 2


def ser(f, sub):
    """f(sqrt z) with the first terms taken off, for small z too"""
    def g(z):
        z = mpf(z)
        if z < mpf(10) ** -30:
            z = mpf(10) ** -30
        return sub(f(sqrt(z)), sqrt(z), z)
    return g


eps = mpf(10) ** -30
mp.prec = 160
ps, es = fit(ser(sin, lambda y, x, z: (y / x - 1) / z), eps, q, 7)
pc, ec = fit(ser(cos, lambda y, x, z: (y - 1 + z / 2) / z**2), eps, q, 7)
mp.prec = 400
out.append(f'/* sin(x) = x + x^3 P(x^2), cos(x) = 1 - x^2/2 + x^4 P(x^2): off by at most 2^{es:.0f}, 2^{ec:.0f} */')
out.append('_Alignas(16) static const double SIN_COS_P[7][2] = {' + ', '.join('{%s, %s}' % (h(a), h(b)) for a, b in zip(ps, pc)) + '};')
poly('SINF_P', ser(sin, lambda y, x, z: (y / x - 1) / z), eps, q, 4, 'sin(x), short')
poly('COSF_P', ser(cos, lambda y, x, z: (y - 1 + z / 2) / z**2), eps, q, 4, 'cos(x), short')

# ---- atan, asin ----
rows = [(0, 1, 0, 0)]
for i in range(80):  # c in the middle of each eighth of a doubling, from 1/16 to 64
    c = (mpf(8 + i % 8) + mpf(1) / 2) / 8 * mpf(2) ** (i // 8 - 4)
    rows.append((c, 1, atan(c), atan(c) - mpf(d(atan(c)))))
rows.append((1, 0, pi / 2, pi / 2 - mpf(d(pi / 2))))
table('ATAN_T', rows, 'c, 1, atan(c) in two parts; the last row stands for an infinite c', 4)
poly('ATAN_P', ser(atan, lambda y, x, z: (y / x - 1) / z), eps, (mpf(1) / 16 + mpf(1) / 1000)**2, 6, 'atan(x) = x + x^3 P(x^2) for x up to 1/16')
poly('ATANF_P', ser(atan, lambda y, x, z: (y / x - 1) / z), eps, 1, 12, 'atan(x), short')
poly('ASIN_P', ser(asin, lambda y, x, z: (y / x - 1) / z), eps, mpf(1) / 4, 13, 'asin(x) = x + x^3 P(x^2) for x up to 1/2')
poly('ASINF_P', ser(asin, lambda y, x, z: (y / x - 1) / z), eps, mpf(1) / 4, 7, 'asin(x), short')

# ---- near 0: sinh, tanh, asinh, atanh ----
s = mpf(1) / 16
poly('SINH_P', ser(sinh, lambda y, x, z: (y / x - 1) / z), eps, s, 5, 'x + x^3 P(x^2) for x up to 1/4')
poly('TANH_P', ser(tanh, lambda y, x, z: (y / x - 1) / z), eps, s, 8, 'the same')
poly('ASINH_P', ser(asinh, lambda y, x, z: (y / x - 1) / z), eps, s, 9, 'the same')
poly('ATANH_P', ser(atanh, lambda y, x, z: (y / x - 1) / z), eps, s, 10, 'the same')


# ---- erf, gamma: many short pieces ----
def pieces(name, f, spans, n, note):
    """each row: f at the middle in two parts, then the polynomial of t, -1 to 1 over the piece"""
    rows, worst = [], -999
    mp.prec = 160
    for a, b in spans:
        c, r = (a + b) / 2, (b - a) / 2
        k, e = fit(lambda t: f(c + r * t), -1, 1, n)
        worst = max(worst, e - float(log(abs(k[0]), 2)))
        rows.append((k[0], k[0] - mpf(d(k[0]))) + tuple(k[1:]))
    mp.prec = 400
    table(name, rows, f'{note}: off by at most 2^{worst:.0f} of the result', n + 1)


def octaves(lo, count):
    """eight pieces for every doubling, from lo"""
    r = []
    for o in range(count):
        w = mpf(lo) * 2**o / 8
        r += [(mpf(lo) * 2**o + i * w, mpf(lo) * 2**o + (i + 1) * w) for i in range(8)]
    return r


poly('ERF_P', ser(erf, lambda y, x, z: y / x), eps, mpf(1) / 4, 9, 'erf(x) = x P(x^2) for x up to 1/2')
define('ERF_P0_LO', 2 / sqrt(pi) - mpf(d(2 / sqrt(pi))))
pieces('ERF_T', erf, [(mpf(i) / 8, mpf(i + 1) / 8) for i in range(4, 48)], 10, 'erf from 1/2 to 6, in steps of 1/8')
pieces('ERFC_T', lambda x: erfc(x) * exp(x * x), octaves(mpf(1) / 2, 6), 12, 'erfc(x) e^(x^2) from 1/2 to 32')
pieces('GAMMA_T', gamma, [(1 + mpf(i) / 16, 1 + mpf(i + 1) / 16) for i in range(16)], 10, 'gamma from 1 to 2, in steps of 1/16')


def lgroot(x):
    if abs(x - 1) < eps or abs(x - 2) < eps:
        x += 2 * eps
    return loggamma(x) / ((x - 1) * (x - 2))


pieces('LGR_T', lgroot, octaves(1, 2), 11, 'lgamma(x) / ((x-1)(x-2)) from 1 to 4')
pieces('LGS_T', lgroot, [(1 - mpf(8 - i) / 16, 1 - mpf(7 - i) / 16) for i in range(8)], 11, 'the same from 1/2 to 1')
pieces('LG_T', loggamma, octaves(4, 2), 11, 'lgamma from 4 to 16')
define('LG_C_HI', log(2 * pi) / 2 - mpf(1) / 2)
define('LG_C_LO', log(2 * pi) / 2 - mpf(1) / 2 - mpf(d(log(2 * pi) / 2 - mpf(1) / 2)))
st = [mpf(1) / 12, -mpf(1) / 360, mpf(1) / 1260, -mpf(1) / 1680, mpf(5) / 5940, -mpf(691) / 360360, mpf(1) / 156]
out.append("/* Stirling's series in 1/x */")
out.append('static const double STIRLING[7] = {' + ', '.join(h(v) for v in st) + '};')

path = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'lib', 'ckmath_tables.h')
with open(path, 'w', newline='\n') as f:
    f.write('/* ckmath_tables.h - made by tools/ckmath_tables.py: change that, not this. Included by ckmath.c alone. */\n')
    f.write('/* clang-format off */\n' + '\n'.join(out) + '\n')
print(len(out), 'lines')
