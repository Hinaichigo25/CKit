#define __USE_MINGW_ANSI_STDIO 1
#include "pyjson.h"

#include <inttypes.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int pyj_buf_reserve(pyj_buf *b, size_t extra) {
    if (b->oom) {
        return -1;
    }
    if (extra > SIZE_MAX - b->len - 1) {
        b->oom = 1;
        return -1;
    }
    size_t need = b->len + extra + 1;
    if (need <= b->cap) {
        return 0;
    }
    size_t ncap = b->cap ? b->cap : 64;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) {
            ncap = need;
            break;
        }
        ncap *= 2;
    }
    char *p = (char *)realloc(b->data, ncap);
    if (!p) {
        b->oom = 1;
        return -1;
    }
    b->data = p;
    b->cap = ncap;
    return 0;
}

void pyj_buf_init(pyj_buf *b) {
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

void pyj_buf_free(pyj_buf *b) {
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

int pyj_buf_append(pyj_buf *b, const char *s, size_t n) {
    if (pyj_buf_reserve(b, n) != 0) {
        return -1;
    }
    if (n > 0) {
        memcpy(b->data + b->len, s, n);
        b->len += n;
    }
    b->data[b->len] = '\0';
    return 0;
}

int pyj_buf_puts(pyj_buf *b, const char *s) {
    return pyj_buf_append(b, s, strlen(s));
}

int pyj_buf_putc(pyj_buf *b, char c) {
    return pyj_buf_append(b, &c, 1);
}

static int pyj_buf_repeat(pyj_buf *b, char c, size_t count) {
    if (count == 0) {
        return 0;
    }
    if (pyj_buf_reserve(b, count) != 0) {
        return -1;
    }
    memset(b->data + b->len, (unsigned char)c, count);
    b->len += count;
    b->data[b->len] = '\0';
    return 0;
}

static uint32_t next_utf8_cp(const uint8_t *s, size_t len, size_t *pos) {
    uint8_t b0 = s[*pos];
    if (b0 < 0x80) {
        (*pos)++;
        return b0;
    }
    if ((b0 & 0xE0) == 0xC0 && *pos + 1 < len) {
        uint8_t b1 = s[*pos + 1];
        if ((b1 & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(b0 & 0x1F) << 6) | (uint32_t)(b1 & 0x3F);
            if (cp >= 0x80) {
                *pos += 2;
                return cp;
            }
        }
    } else if ((b0 & 0xF0) == 0xE0 && *pos + 2 < len) {
        uint8_t b1 = s[*pos + 1];
        uint8_t b2 = s[*pos + 2];
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(b0 & 0x0F) << 12) |
                          ((uint32_t)(b1 & 0x3F) << 6) |
                          (uint32_t)(b2 & 0x3F);
            if (cp >= 0x800) {
                *pos += 3;
                return cp;
            }
        }
    } else if ((b0 & 0xF8) == 0xF0 && *pos + 3 < len) {
        uint8_t b1 = s[*pos + 1];
        uint8_t b2 = s[*pos + 2];
        uint8_t b3 = s[*pos + 3];
        if ((b1 & 0xC0) == 0x80 && (b2 & 0xC0) == 0x80 && (b3 & 0xC0) == 0x80) {
            uint32_t cp = ((uint32_t)(b0 & 0x07) << 18) |
                          ((uint32_t)(b1 & 0x3F) << 12) |
                          ((uint32_t)(b2 & 0x3F) << 6) |
                          (uint32_t)(b3 & 0x3F);
            if (cp >= 0x10000 && cp <= 0x10FFFF) {
                *pos += 4;
                return cp;
            }
        }
    }
    (*pos)++;
    return b0;
}

static int append_u_escape(pyj_buf *out, uint32_t u16) {
    char hex[7];
    snprintf(hex, sizeof(hex), "\\u%04x", (unsigned)(u16 & 0xFFFFu));
    return pyj_buf_append(out, hex, 6);
}

static int quote(pyj_buf *out, const char *utf8, size_t len, bool ascii) {
    const uint8_t *s = (const uint8_t *)utf8;
    if (pyj_buf_putc(out, '"') != 0) {
        return -1;
    }
    size_t pos = 0;
    while (pos < len) {
        uint32_t c = next_utf8_cp(s, len, &pos);
        switch (c) {
        case 0x22:
            if (pyj_buf_puts(out, "\\\"") != 0) return -1;
            break;
        case 0x5C:
            if (pyj_buf_puts(out, "\\\\") != 0) return -1;
            break;
        case 0x0A:
            if (pyj_buf_puts(out, "\\n") != 0) return -1;
            break;
        case 0x0D:
            if (pyj_buf_puts(out, "\\r") != 0) return -1;
            break;
        case 0x09:
            if (pyj_buf_puts(out, "\\t") != 0) return -1;
            break;
        case 0x08:
            if (pyj_buf_puts(out, "\\b") != 0) return -1;
            break;
        case 0x0C:
            if (pyj_buf_puts(out, "\\f") != 0) return -1;
            break;
        default:
            if (!ascii && c >= 0x7F) {
                char u[4];
                size_t n = 0;
                if (c < 0x80) u[n++] = (char)c;
                else if (c < 0x800) u[n++] = (char)(0xC0 | c >> 6);
                else {
                    if (c < 0x10000) u[n++] = (char)(0xE0 | c >> 12);
                    else u[n++] = (char)(0xF0 | c >> 18), u[n++] = (char)(0x80 | (c >> 12 & 0x3F));
                    u[n++] = (char)(0x80 | (c >> 6 & 0x3F));
                }
                if (c >= 0x80) u[n++] = (char)(0x80 | (c & 0x3F));
                if (pyj_buf_append(out, u, n) != 0) return -1;
            } else if (c < 0x20 || c > 0x7E) {
                if (c > 0xFFFF) {
                    uint32_t v = c - 0x10000;
                    if (append_u_escape(out, 0xD800u + (v >> 10)) != 0) return -1;
                    if (append_u_escape(out, 0xDC00u + (v & 0x3FFu)) != 0) return -1;
                } else {
                    if (append_u_escape(out, c) != 0) return -1;
                }
            } else {
                if (pyj_buf_putc(out, (char)c) != 0) return -1;
            }
            break;
        }
    }
    return pyj_buf_putc(out, '"');
}
int pyj_quote(pyj_buf *out, const char *utf8, size_t len) { return quote(out, utf8, len, true); }
int pyj_quote_utf8(pyj_buf *out, const char *utf8, size_t len) { return quote(out, utf8, len, false); }

static int roundtrip_sci(double ax, int sig_digits, char *out, size_t cap) {
    snprintf(out, cap, "%.*e", sig_digits - 1, ax);
    char *end = NULL;
    double parsed = strtod(out, &end);
    return parsed == ax;
}

static void shortest_digits(double ax, char *digits, size_t digits_cap, int *out_len, int *out_point) {
    char tmp[64];
    int p = 15;
    if (!roundtrip_sci(ax, 15, tmp, sizeof(tmp))) {
        if (roundtrip_sci(ax, 16, tmp, sizeof(tmp))) {
            p = 16;
        } else {
            p = 17;
            snprintf(tmp, sizeof(tmp), "%.16e", ax);
        }
    } else {
        for (int k = 1; k <= 15; k++) {
            if (roundtrip_sci(ax, k, tmp, sizeof(tmp))) {
                p = k;
                break;
            }
        }
    }
    (void)p;

    char *e_ptr = strchr(tmp, 'e');
    if (!e_ptr) {
        e_ptr = strchr(tmp, 'E');
    }
    long e10 = e_ptr ? strtol(e_ptr + 1, NULL, 10) : 0;
    size_t mant_len = e_ptr ? (size_t)(e_ptr - tmp) : strlen(tmp);

    int dlen = 0;
    for (size_t i = 0; i < mant_len && (size_t)(dlen + 1) < digits_cap; i++) {
        if (tmp[i] >= '0' && tmp[i] <= '9') {
            digits[dlen++] = tmp[i];
        }
    }
    while (dlen > 0 && digits[dlen - 1] == '0') {
        dlen--;
    }
    digits[dlen] = '\0';
    *out_len = dlen;
    *out_point = (int)e10 + 1;
}

int pyj_repr_append(pyj_buf *out, double f) {
    if (isnan(f)) {
        return pyj_buf_puts(out, "nan");
    }
    if (isinf(f)) {
        return pyj_buf_puts(out, signbit(f) ? "-inf" : "inf");
    }
    if (signbit(f)) {
        if (pyj_buf_putc(out, '-') != 0) return -1;
    }
    if (f == 0.0) {
        return pyj_buf_puts(out, "0.0");
    }

    char digits[32];
    int dlen = 0;
    int point = 0;
    shortest_digits(fabs(f), digits, sizeof(digits), &dlen, &point);
    if (dlen == 0) {
        return pyj_buf_puts(out, "0.0");
    }

    int exp = point - 1;
    if (exp >= -4 && exp < 16) {
        if (point <= 0) {
            if (pyj_buf_puts(out, "0.") != 0) return -1;
            if (pyj_buf_repeat(out, '0', (size_t)(-point)) != 0) return -1;
            return pyj_buf_append(out, digits, (size_t)dlen);
        }
        if (point >= dlen) {
            if (pyj_buf_append(out, digits, (size_t)dlen) != 0) return -1;
            if (pyj_buf_repeat(out, '0', (size_t)(point - dlen)) != 0) return -1;
            return pyj_buf_puts(out, ".0");
        }
        if (pyj_buf_append(out, digits, (size_t)point) != 0) return -1;
        if (pyj_buf_putc(out, '.') != 0) return -1;
        return pyj_buf_append(out, digits + point, (size_t)(dlen - point));
    }

    if (pyj_buf_putc(out, digits[0]) != 0) return -1;
    if (dlen > 1) {
        if (pyj_buf_putc(out, '.') != 0) return -1;
        if (pyj_buf_append(out, digits + 1, (size_t)(dlen - 1)) != 0) return -1;
    }
    char ebuf[16];
    int n = snprintf(ebuf, sizeof(ebuf), "e%c%02d", exp < 0 ? '-' : '+', exp < 0 ? -exp : exp);
    return pyj_buf_append(out, ebuf, (size_t)n);
}

int pyj_repr_double(double f, char *buf, size_t cap) {
    if (!buf || cap == 0) {
        return -1;
    }
    pyj_buf b;
    pyj_buf_init(&b);
    if (pyj_repr_append(&b, f) != 0) {
        pyj_buf_free(&b);
        return -1;
    }
    int ok = (b.len + 1 <= cap) ? 0 : -1;
    size_t copy_len = b.len < cap - 1 ? b.len : cap - 1;
    if (copy_len > 0) {
        memcpy(buf, b.data, copy_len);
    }
    buf[copy_len] = '\0';
    int n = (int)b.len;
    pyj_buf_free(&b);
    return ok == 0 ? n : -1;
}

double pyj_round(double x, int places) {
    if (isnan(x) || isinf(x)) {
        return x;
    }
    char tmp[128];
    if (places < 0) {
        double scale = pow(10.0, (double)(-places));
        double scaled = x / scale;
        snprintf(tmp, sizeof(tmp), "%.0f", scaled);
        return strtod(tmp, NULL) * scale;
    }
    snprintf(tmp, sizeof(tmp), "%.*f", places, x);
    return strtod(tmp, NULL);
}

int pyj_gformat(double f, char *buf, size_t cap) {
    if (!buf || cap == 0) {
        return -1;
    }
    if (isnan(f)) {
        return snprintf(buf, cap, "nan") < (int)cap ? (int)strlen(buf) : -1;
    }
    if (isinf(f)) {
        return snprintf(buf, cap, signbit(f) ? "-inf" : "inf") < (int)cap ? (int)strlen(buf) : -1;
    }
    if (f == 0.0) {
        const char *z = signbit(f) ? "-0" : "0";
        return snprintf(buf, cap, "%s", z) < (int)cap ? (int)strlen(buf) : -1;
    }
    double af = fabs(f);
    int exp = (int)floor(log10(af));
    char tmp[128];
    if (exp < -4 || exp >= 6) {
        snprintf(tmp, sizeof(tmp), "%.5e", f);
        char *e_ptr = strchr(tmp, 'e');
        if (!e_ptr) {
            e_ptr = strchr(tmp, 'E');
        }
        long e_val = e_ptr ? strtol(e_ptr + 1, NULL, 10) : 0;
        size_t mlen = e_ptr ? (size_t)(e_ptr - tmp) : strlen(tmp);
        char mant[64];
        if (mlen >= sizeof(mant)) mlen = sizeof(mant) - 1;
        memcpy(mant, tmp, mlen);
        mant[mlen] = '\0';
        if (strchr(mant, '.')) {
            while (mlen > 0 && mant[mlen - 1] == '0') {
                mant[--mlen] = '\0';
            }
            if (mlen > 0 && mant[mlen - 1] == '.') {
                mant[--mlen] = '\0';
            }
        }
        int n = snprintf(buf, cap, "%se%c%02ld", mant, e_val < 0 ? '-' : '+',
                         e_val < 0 ? -e_val : e_val);
        return (n >= 0 && (size_t)n < cap) ? n : -1;
    }

    int dec = 5 - exp;
    if (dec < 0) dec = 0;
    snprintf(tmp, sizeof(tmp), "%.*f", dec, f);
    size_t len = strlen(tmp);
    if (strchr(tmp, '.')) {
        while (len > 0 && tmp[len - 1] == '0') {
            tmp[--len] = '\0';
        }
        if (len > 0 && tmp[len - 1] == '.') {
            tmp[--len] = '\0';
        }
    }
    if (len + 1 > cap) {
        return -1;
    }
    memcpy(buf, tmp, len + 1);
    return (int)len;
}

static pyj_val *alloc_val(pyj_kind kind) {
    pyj_val *v = (pyj_val *)calloc(1, sizeof(pyj_val));
    if (v) {
        v->kind = kind;
    }
    return v;
}

pyj_val *pyj_null(void) { return alloc_val(PYJ_NULL); }

pyj_val *pyj_bool(bool b) {
    pyj_val *v = alloc_val(PYJ_BOOL);
    if (v) v->u.bval = b;
    return v;
}

pyj_val *pyj_int(int64_t val) {
    pyj_val *v = alloc_val(PYJ_INT);
    if (v) v->u.ival = val;
    return v;
}

pyj_val *pyj_float(double val) {
    pyj_val *v = alloc_val(PYJ_FLOAT);
    if (v) v->u.fval = val;
    return v;
}

pyj_val *pyj_strn(const char *s, size_t len) {
    pyj_val *v = alloc_val(PYJ_STRING);
    if (!v) return NULL;
    char *copy = (char *)malloc(len + 1);
    if (!copy) {
        free(v);
        return NULL;
    }
    if (len > 0 && s) {
        memcpy(copy, s, len);
    }
    copy[len] = '\0';
    v->u.sval.ptr = copy;
    v->u.sval.len = len;
    return v;
}

pyj_val *pyj_str(const char *s) {
    return pyj_strn(s ? s : "", s ? strlen(s) : 0);
}

pyj_val *pyj_array(void) { return alloc_val(PYJ_ARRAY); }
pyj_val *pyj_object(void) { return alloc_val(PYJ_OBJECT); }

int pyj_array_push(pyj_val *arr, pyj_val *item) {
    if (!arr || arr->kind != PYJ_ARRAY || !item) {
        return -1;
    }
    if (arr->u.arr.len == arr->u.arr.cap) {
        size_t ncap = arr->u.arr.cap ? arr->u.arr.cap * 2 : 8;
        pyj_val **p = (pyj_val **)realloc(arr->u.arr.items, ncap * sizeof(pyj_val *));
        if (!p) return -1;
        arr->u.arr.items = p;
        arr->u.arr.cap = ncap;
    }
    arr->u.arr.items[arr->u.arr.len++] = item;
    return 0;
}

int pyj_object_set(pyj_val *obj, const char *key, pyj_val *val) {
    if (!obj || obj->kind != PYJ_OBJECT || !key || !val) {
        return -1;
    }
    size_t klen = strlen(key);
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        pyj_kv *e = &obj->u.obj.entries[i];
        if (e->key_len == klen && memcmp(e->key, key, klen) == 0) {
            pyj_free(e->val);
            e->val = val;
            return 0;
        }
    }
    if (obj->u.obj.len == obj->u.obj.cap) {
        size_t ncap = obj->u.obj.cap ? obj->u.obj.cap * 2 : 8;
        pyj_kv *p = (pyj_kv *)realloc(obj->u.obj.entries, ncap * sizeof(pyj_kv));
        if (!p) return -1;
        obj->u.obj.entries = p;
        obj->u.obj.cap = ncap;
    }
    char *kcopy = (char *)malloc(klen + 1);
    if (!kcopy) return -1;
    memcpy(kcopy, key, klen + 1);
    pyj_kv *e = &obj->u.obj.entries[obj->u.obj.len++];
    e->key = kcopy;
    e->key_len = klen;
    e->val = val;
    return 0;
}

bool pyj_object_del(pyj_val *obj, const char *key) {
    if (!obj || obj->kind != PYJ_OBJECT || !key) return false;
    size_t klen = strlen(key);
    for (size_t i = 0; i < obj->u.obj.len; i++) {
        pyj_kv *e = &obj->u.obj.entries[i];
        if (e->key_len != klen || memcmp(e->key, key, klen) != 0) continue;
        free(e->key);
        pyj_free(e->val);
        memmove(e, e + 1, (--obj->u.obj.len - i) * sizeof *e);
        return true;
    }
    return false;
}

void pyj_free(pyj_val *v) {
    if (!v) return;
    switch (v->kind) {
    case PYJ_STRING:
        free(v->u.sval.ptr);
        break;
    case PYJ_ARRAY:
        for (size_t i = 0; i < v->u.arr.len; i++) {
            pyj_free(v->u.arr.items[i]);
        }
        free(v->u.arr.items);
        break;
    case PYJ_OBJECT:
        for (size_t i = 0; i < v->u.obj.len; i++) {
            free(v->u.obj.entries[i].key);
            pyj_free(v->u.obj.entries[i].val);
        }
        free(v->u.obj.entries);
        break;
    default:
        break;
    }
    free(v);
}

static int dump_into(const pyj_val *v, int indent, int level, bool ascii, pyj_buf *out) {
    if (!v) {
        return pyj_buf_puts(out, "null");
    }
    switch (v->kind) {
    case PYJ_NULL:
        return pyj_buf_puts(out, "null");
    case PYJ_BOOL:
        return pyj_buf_puts(out, v->u.bval ? "true" : "false");
    case PYJ_INT: {
        char num[32];
        int n = snprintf(num, sizeof(num), "%" PRId64, v->u.ival);
        return pyj_buf_append(out, num, (size_t)n);
    }
    case PYJ_FLOAT:
        if (isnan(v->u.fval)) return pyj_buf_puts(out, "NaN");
        if (isinf(v->u.fval)) return pyj_buf_puts(out, signbit(v->u.fval) ? "-Infinity" : "Infinity");
        return pyj_repr_append(out, v->u.fval);
    case PYJ_STRING:
        return quote(out, v->u.sval.ptr, v->u.sval.len, ascii);
    case PYJ_ARRAY: {
        if (v->u.arr.len == 0) {
            return pyj_buf_puts(out, "[]");
        }
        if (pyj_buf_putc(out, '[') != 0) return -1;
        for (size_t i = 0; i < v->u.arr.len; i++) {
            if (indent < 0) {
                if (i > 0 && pyj_buf_puts(out, ", ") != 0) return -1;
            } else {
                if (i > 0 && pyj_buf_putc(out, ',') != 0) return -1;
                if (pyj_buf_putc(out, '\n') != 0) return -1;
                if (pyj_buf_repeat(out, ' ', (size_t)(indent * (level + 1))) != 0) return -1;
            }
            if (dump_into(v->u.arr.items[i], indent, level + 1, ascii, out) != 0) return -1;
        }
        if (indent >= 0) {
            if (pyj_buf_putc(out, '\n') != 0) return -1;
            if (pyj_buf_repeat(out, ' ', (size_t)(indent * level)) != 0) return -1;
        }
        return pyj_buf_putc(out, ']');
    }
    case PYJ_OBJECT: {
        if (v->u.obj.len == 0) {
            return pyj_buf_puts(out, "{}");
        }
        if (pyj_buf_putc(out, '{') != 0) return -1;
        for (size_t i = 0; i < v->u.obj.len; i++) {
            if (indent < 0) {
                if (i > 0 && pyj_buf_puts(out, ", ") != 0) return -1;
            } else {
                if (i > 0 && pyj_buf_putc(out, ',') != 0) return -1;
                if (pyj_buf_putc(out, '\n') != 0) return -1;
                if (pyj_buf_repeat(out, ' ', (size_t)(indent * (level + 1))) != 0) return -1;
            }
            const pyj_kv *e = &v->u.obj.entries[i];
            if (quote(out, e->key, e->key_len, ascii) != 0) return -1;
            if (pyj_buf_puts(out, ": ") != 0) return -1;
            if (dump_into(e->val, indent, level + 1, ascii, out) != 0) return -1;
        }
        if (indent >= 0) {
            if (pyj_buf_putc(out, '\n') != 0) return -1;
            if (pyj_buf_repeat(out, ' ', (size_t)(indent * level)) != 0) return -1;
        }
        return pyj_buf_putc(out, '}');
    }
    }
    return -1;
}

int pyj_dumps_buf(pyj_buf *out, const pyj_val *v, int indent) {
    return dump_into(v, indent, 0, true, out);
}

static char *dumps(const pyj_val *v, int indent, bool ascii) {
    pyj_buf b;
    pyj_buf_init(&b);
    if (dump_into(v, indent, 0, ascii, &b) != 0) {
        pyj_buf_free(&b);
        return NULL;
    }
    return b.data;
}

char *pyj_dumps(const pyj_val *v, int indent) { return dumps(v, indent, true); }
char *pyj_dumps_utf8(const pyj_val *v, int indent) { return dumps(v, indent, false); }
