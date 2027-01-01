#define __USE_MINGW_ANSI_STDIO 1
#include "ckjson.h"

#if (defined(__x86_64__) || defined(_M_X64)) && !defined(CK_NO_X86_SIMD)
#include <emmintrin.h>
#endif
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DEEPEST 512

typedef struct {
    const char *p, *end, *start;
    ck_arena *mem;
    pyj_kv *v; /* what the open arrays and objects hold so far, each on top of the one around it */
    size_t n, cap;
    int depth;
    const char *what; /* the error; p stays where it is */
} reader;

static void *fail(reader *r, const char *what) {
    r->what = what;
    return NULL;
}

static void skip(reader *r) {
    while (r->p < r->end && (*r->p == ' ' || *r->p == '\n' || *r->p == '\r' || *r->p == '\t')) r->p++;
}

static pyj_val *new_val(reader *r, pyj_kind kind) {
    pyj_val *v = ck_arena_alloc(r->mem, sizeof *v);
    *v = (pyj_val){.kind = kind};
    return v;
}

/* ---------------------------------------------------------------- text */

/* The first quote, backslash or control character from p on, or end. */
static const char *plain(const char *p, const char *end) {
#if (defined(__x86_64__) || defined(_M_X64)) && !defined(CK_NO_X86_SIMD)
    for (; end - p >= 16; p += 16) {
        __m128i x = _mm_loadu_si128((const __m128i *)p);
        __m128i stop = _mm_or_si128(_mm_or_si128(_mm_cmpeq_epi8(x, _mm_set1_epi8('"')), _mm_cmpeq_epi8(x, _mm_set1_epi8('\\'))),
                                    _mm_cmpeq_epi8(_mm_min_epu8(x, _mm_set1_epi8(0x1F)), x));
        int bits = _mm_movemask_epi8(stop);
        if (bits) return p + __builtin_ctz((unsigned)bits);
    }
#endif
    while (p < end && *p != '"' && *p != '\\' && (unsigned char)*p >= 0x20) p++;
    return p;
}

/* Four hex digits before end, or -1. */
static int hex4(const char *p, const char *end) {
    int v = 0;
    if (end - p < 4) return -1;
    for (int i = 0; i < 4; i++) {
        int c = p[i], low = c | 0x20;
        if (c >= '0' && c <= '9') v = v * 16 + c - '0';
        else if (low >= 'a' && low <= 'f') v = v * 16 + low - 'a' + 10;
        else return -1;
    }
    return v;
}

/* The text at r->p, which is on its opening quote. */
static char *read_text(reader *r, size_t *len) {
    const char *from = r->p + 1, *p = plain(from, r->end), *close = p;
    if (p < r->end && *p == '"') { /* nothing to decode */
        r->p = p + 1;
        *len = (size_t)(p - from);
        return ck_arena_strndup(r->mem, from, *len);
    }
    while (close < r->end && *close == '\\') close = r->end - close < 2 ? r->end : plain(close + 2, r->end);
    if (close == r->end) return fail(r, "this text never ends");
    if (*close != '"') {
        r->p = close;
        return fail(r, "control character in a text");
    }
    char *s = ck_arena_alloc(r->mem, (size_t)(close - from) + 1), *o = s; /* decoding only ever makes it shorter */
    for (const char *run = from;; run = p, p = plain(p, close)) {
        memcpy(o, run, (size_t)(p - run));
        o += p - run;
        if (p == close) break;
        static const char name[] = "\"\\/bfnrt", is[] = "\"\\/\b\f\n\r\t";
        const char *at = strchr(name, p[1]);
        if (at && p[1]) {
            *o++ = is[at - name];
            p += 2;
            continue;
        }
        int c = p[1] == 'u' ? hex4(p + 2, close) : -1;
        if (c < 0) {
            r->p = p;
            return fail(r, "unknown escape");
        }
        uint32_t cp = (uint32_t)c;
        p += 6;
        if (c >= 0xD800 && c < 0xDC00 && close - p >= 6 && p[0] == '\\' && p[1] == 'u') {
            int low = hex4(p + 2, close);
            if (low >= 0xDC00 && low < 0xE000) cp = 0x10000 + ((cp - 0xD800) << 10) + (uint32_t)(low - 0xDC00), p += 6;
        }
        o += ck_utf8_put(cp, o);
    }
    *o = '\0';
    r->p = close + 1;
    *len = (size_t)(o - s);
    return s;
}

/* ---------------------------------------------------------------- numbers */

static bool digit(const reader *r) { return r->p < r->end && (unsigned)(*r->p - '0') < 10; }

static pyj_val *read_number(reader *r) {
    const char *from = r->p;
    bool neg = *r->p == '-', whole = true;
    r->p += neg;
    uint64_t m = 0;
    int64_t e = 0;
    const char *first = r->p;
    if (!digit(r)) return fail(r, "unexpected character");
    if (*r->p == '0') r->p++;
    else
        for (; digit(r); r->p++) m = m * 10 + (unsigned)(*r->p - '0');
    ptrdiff_t digits = r->p - first;
    if (r->p < r->end && *r->p == '.') {
        whole = false;
        const char *point = ++r->p;
        if (!digit(r)) return fail(r, "expected a digit");
        if (!m)
            while (r->p < r->end && *r->p == '0') r->p++;
        const char *real = r->p;
        for (; digit(r); r->p++) m = m * 10 + (unsigned)(*r->p - '0');
        digits = first[0] == '0' ? r->p - real : digits + (r->p - point);
        e = point - r->p;
    }
    if (r->p < r->end && (*r->p == 'e' || *r->p == 'E')) {
        whole = false;
        r->p++;
        bool minus = r->p < r->end && *r->p == '-';
        r->p += minus || (r->p < r->end && *r->p == '+');
        if (!digit(r)) return fail(r, "expected a digit");
        int64_t x = 0;
        for (; digit(r); r->p++)
            if (x < 100000) x = x * 10 + (*r->p - '0');
        e += minus ? -x : x;
    }
    if (whole && (digits < 19 || (digits == 19 && m <= (uint64_t)INT64_MAX + neg))) {
        pyj_val *v = new_val(r, PYJ_INT);
        v->u.ival = (int64_t)(neg ? 0 - m : m);
        return v;
    }
    pyj_val *v = new_val(r, PYJ_FLOAT);
    if (digits <= 19 && !m) v->u.fval = neg ? -0.0 : 0.0;
    else if (digits <= 19 && e >= -27 && e <= 27) {
        double x = ck_scale10(m, (int)e);
        v->u.fval = neg ? -x : x;
    } else { /* very long, large or small; a copy because the text may end right behind the number */
        char b[64], *s = r->p - from < 64 ? b : ck_arena_alloc(r->mem, (size_t)(r->p - from) + 1);
        memcpy(s, from, (size_t)(r->p - from));
        s[r->p - from] = '\0';
        v->u.fval = ck_strtod(s, NULL);
    }
    return v;
}

/* ---------------------------------------------------------------- arrays and objects */

static bool same_key(const pyj_kv *a, const pyj_kv *b) {
    return a->key_len == b->key_len && memcmp(a->key, b->key, a->key_len) == 0;
}

/* A key that comes twice keeps its first place and its last value, like in Python. Returns how many are left. */
static size_t drop_repeated(pyj_kv *v, size_t n) {
    size_t out = 0, mask = 31;
    if (n <= 16) {
        for (size_t i = 0; i < n; i++) {
            size_t k = 0;
            while (k < out && !same_key(&v[k], &v[i])) k++;
            if (k < out) v[k].val = v[i].val;
            else v[out++] = v[i];
        }
        return out;
    }
    while (mask < n * 2) mask = mask * 2 + 1;
    size_t *slot = ck_calloc(mask + 1, sizeof *slot); /* place in v, plus 1; 0 is free */
    for (size_t i = 0; i < n; i++) {
        uint64_t h = 14695981039346656037ull;
        for (size_t k = 0; k < v[i].key_len; k++) h = (h ^ (unsigned char)v[i].key[k]) * 1099511628211ull;
        size_t s = (size_t)(h ^ h >> 32) & mask;
        while (slot[s] && !same_key(&v[slot[s] - 1], &v[i])) s = (s + 1) & mask;
        if (slot[s]) v[slot[s] - 1].val = v[i].val;
        else {
            v[out++] = v[i];
            slot[s] = out;
        }
    }
    free(slot);
    return out;
}

static pyj_val *read_value(reader *r);

static pyj_val *read_many(reader *r, bool obj) {
    char close = obj ? '}' : ']';
    size_t base = r->n;
    if (++r->depth > DEEPEST) return fail(r, "nested too deep");
    r->p++;
    skip(r);
    if (r->p < r->end && *r->p == close) r->p++;
    else
        for (;;) {
            pyj_kv kv = {0};
            if (obj) {
                skip(r);
                if (r->p >= r->end || *r->p != '"') return fail(r, "expected a key in quotes");
                if (!(kv.key = read_text(r, &kv.key_len))) return NULL;
                skip(r);
                if (r->p >= r->end || *r->p != ':') return fail(r, "expected ':'");
                r->p++;
            }
            if (!(kv.val = read_value(r))) return NULL;
            CK_PUSH(r->v, r->n, r->cap, kv);
            skip(r);
            if (r->p < r->end && *r->p == ',') {
                r->p++;
                continue;
            }
            if (r->p >= r->end || *r->p != close) return fail(r, obj ? "expected ',' or '}'" : "expected ',' or ']'");
            r->p++;
            break;
        }
    r->depth--;
    size_t n = r->n - base;
    pyj_kv *from = r->v + base;
    r->n = base;
    pyj_val *v = new_val(r, obj ? PYJ_OBJECT : PYJ_ARRAY);
    if (!n) return v;
    if (obj) {
        n = drop_repeated(from, n);
        v->u.obj.entries = ck_arena_alloc(r->mem, n * sizeof *from);
        memcpy(v->u.obj.entries, from, n * sizeof *from);
        v->u.obj.len = v->u.obj.cap = n;
    } else {
        v->u.arr.items = ck_arena_alloc(r->mem, n * sizeof *v->u.arr.items);
        for (size_t i = 0; i < n; i++) v->u.arr.items[i] = from[i].val;
        v->u.arr.len = v->u.arr.cap = n;
    }
    return v;
}

static bool word(reader *r, const char *w) {
    size_t n = strlen(w);
    if ((size_t)(r->end - r->p) < n || memcmp(r->p, w, n) != 0) return false;
    r->p += n;
    return true;
}

static pyj_val *read_value(reader *r) {
    skip(r);
    if (r->p >= r->end) return fail(r, "the text ends too early");
    pyj_val *v;
    switch (*r->p) {
    case '{': return read_many(r, true);
    case '[': return read_many(r, false);
    case '"': {
        size_t len;
        char *s = read_text(r, &len);
        if (!s) return NULL;
        v = new_val(r, PYJ_STRING);
        v->u.sval.ptr = s;
        v->u.sval.len = len;
        return v;
    }
    case 't':
    case 'f': {
        bool yes = *r->p == 't';
        if (!word(r, yes ? "true" : "false")) break;
        v = new_val(r, PYJ_BOOL);
        v->u.bval = yes;
        return v;
    }
    case 'n':
        if (!word(r, "null")) break;
        return new_val(r, PYJ_NULL);
    case 'N':
    case 'I': {
        bool nan = *r->p == 'N';
        if (!word(r, nan ? "NaN" : "Infinity")) break;
        v = new_val(r, PYJ_FLOAT);
        v->u.fval = nan ? NAN : INFINITY;
        return v;
    }
    case '-':
        if (word(r, "-Infinity")) {
            v = new_val(r, PYJ_FLOAT);
            v->u.fval = -INFINITY;
            return v;
        }
        return read_number(r);
    default: return read_number(r);
    }
    return fail(r, "unexpected character");
}

/* ---------------------------------------------------------------- documents */

static const pyj_val *read_at(ck_json *d, const char *text, size_t skipped, size_t len, bool all) {
    ck_arena_reset(&d->mem);
    reader r = {.p = text + skipped, .end = text + len, .start = text, .mem = &d->mem};
    const pyj_val *v = read_value(&r);
    free(r.v);
    if (v && all) {
        skip(&r);
        if (r.p != r.end) v = fail(&r, "more text after the end");
    }
    d->error[0] = '\0';
    if (!v) {
        size_t line = 1, column = 1;
        for (const char *p = text + skipped; p < r.p; p++) {
            if (*p == '\n') line++, column = 1;
            else column += ((unsigned char)*p & 0xC0) != 0x80;
        }
        snprintf(d->error, sizeof d->error, "%s at line %zu, column %zu", r.what, line, column);
    }
    return v;
}

const pyj_val *ck_json_read(ck_json *d, const char *text, size_t len) {
    bool mark = len >= 3 && memcmp(text, "\xEF\xBB\xBF", 3) == 0;
    return read_at(d, text, mark ? 3 : 0, len, true);
}

const pyj_val *ck_json_read_file(ck_json *d, const char *path) {
    size_t len;
    char *text = ck_read_file(path, &len);
    if (!text) {
        ck_arena_reset(&d->mem);
        snprintf(d->error, sizeof d->error, "%s", ck_error());
        return NULL;
    }
    const pyj_val *v = ck_json_read(d, text, len);
    free(text);
    return v;
}

const pyj_val *ck_json_find(ck_json *d, const char *text, size_t len) {
    const char *end = text + len;
    for (const char *p = text; p < end && (p = memchr(p, '{', (size_t)(end - p))) != NULL; p++) {
        const pyj_val *v = read_at(d, p, 0, (size_t)(end - p), false);
        if (v) return v;
    }
    snprintf(d->error, sizeof d->error, "there is no whole JSON object in the text");
    return NULL;
}

void ck_json_free(ck_json *d) {
    ck_arena_free(&d->mem);
    d->error[0] = '\0';
}

pyj_val *ck_json_copy(const pyj_val *v) {
    if (!v) return NULL;
    pyj_val *c = ck_alloc(sizeof *c);
    *c = *v;
    if (v->kind == PYJ_STRING) c->u.sval.ptr = ck_strndup(v->u.sval.ptr, v->u.sval.len);
    if (v->kind == PYJ_ARRAY) {
        size_t n = c->u.arr.cap = v->u.arr.len;
        c->u.arr.items = n ? ck_alloc(n * sizeof *c->u.arr.items) : NULL;
        for (size_t i = 0; i < n; i++) c->u.arr.items[i] = ck_json_copy(v->u.arr.items[i]);
    }
    if (v->kind == PYJ_OBJECT) {
        size_t n = c->u.obj.cap = v->u.obj.len;
        c->u.obj.entries = n ? ck_alloc(n * sizeof *c->u.obj.entries) : NULL;
        for (size_t i = 0; i < n; i++) {
            const pyj_kv *e = &v->u.obj.entries[i];
            c->u.obj.entries[i] = (pyj_kv){ck_strndup(e->key, e->key_len), e->key_len, ck_json_copy(e->val)};
        }
    }
    return c;
}

/* ---------------------------------------------------------------- looking things up */

const pyj_val *ck_json_get(const pyj_val *obj, const char *key) {
    if (!obj || obj->kind != PYJ_OBJECT) return NULL;
    size_t n = strlen(key);
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        const pyj_kv *e = &obj->u.obj.entries[i];
        if (e->key_len == n && memcmp(e->key, key, n) == 0) return e->val;
    }
    return NULL;
}

size_t ck_json_len(const pyj_val *v) {
    return !v ? 0 : v->kind == PYJ_ARRAY ? v->u.arr.len : v->kind == PYJ_OBJECT ? v->u.obj.len : 0;
}

const pyj_val *ck_json_at(const pyj_val *v, size_t i) {
    if (i >= ck_json_len(v)) return NULL;
    return v->kind == PYJ_ARRAY ? v->u.arr.items[i] : v->u.obj.entries[i].val;
}

const char *ck_json_key(const pyj_val *obj, size_t i) {
    return obj && obj->kind == PYJ_OBJECT && i < obj->u.obj.len ? obj->u.obj.entries[i].key : NULL;
}

const char *ck_json_str(const pyj_val *v) { return v && v->kind == PYJ_STRING ? v->u.sval.ptr : NULL; }

double ck_json_num(const pyj_val *v, double otherwise) {
    return !v ? otherwise : v->kind == PYJ_INT ? (double)v->u.ival : v->kind == PYJ_FLOAT ? v->u.fval : otherwise;
}

int64_t ck_json_int(const pyj_val *v, int64_t otherwise) {
    if (v && v->kind == PYJ_INT) return v->u.ival;
    if (v && v->kind == PYJ_FLOAT && v->u.fval >= -0x1p63 && v->u.fval < 0x1p63) return (int64_t)v->u.fval;
    return otherwise;
}

bool ck_json_bool(const pyj_val *v, bool otherwise) { return v && v->kind == PYJ_BOOL ? v->u.bval : otherwise; }
bool ck_json_is_null(const pyj_val *v) { return !v || v->kind == PYJ_NULL; }
