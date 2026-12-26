/*
 * pyjson.h - Python-compatible text for numbers and JSON (C17).
 *
 * Matches Python's output byte for byte:
 *   - pyj_repr_double: repr(float) / str(float): shortest round-trip, ".0" on
 *     whole numbers, scientific below 1e-4 and from 1e16 ("1e-05", "1.5e+16").
 *   - pyj_round: round(x, places) for floats.
 *   - pyj_gformat: format(f, 'g') (6 significant digits, trimmed).
 *   - pyj_quote: json.dumps string escaping with ensure_ascii=True.
 *   - pyj_dumps: json.dumps(v) or json.dumps(v, indent=k) with insertion-ordered
 *     objects and Python's exact separators (", " and ": ", or "," at line ends).
 *   - pyj_quote_utf8, pyj_dumps_utf8: the same with ensure_ascii=False. Both
 *     read a byte that is not UTF-8 as the character of that number (FF: "\u00ff").
 */
#ifndef CKIT_PYJSON_H
#define CKIT_PYJSON_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct pyj_buf {
    char *data;
    size_t len;
    size_t cap;
    int oom;
} pyj_buf;

void pyj_buf_init(pyj_buf *b);
void pyj_buf_free(pyj_buf *b);
int pyj_buf_append(pyj_buf *b, const char *s, size_t n);
int pyj_buf_puts(pyj_buf *b, const char *s);
int pyj_buf_putc(pyj_buf *b, char c);

int pyj_quote(pyj_buf *out, const char *utf8, size_t len);
int pyj_quote_utf8(pyj_buf *out, const char *utf8, size_t len);
int pyj_repr_double(double f, char *buf, size_t cap);
int pyj_repr_append(pyj_buf *out, double f);
double pyj_round(double x, int places);
int pyj_gformat(double f, char *buf, size_t cap);

typedef enum pyj_kind {
    PYJ_NULL = 0,
    PYJ_BOOL,
    PYJ_INT,
    PYJ_FLOAT,
    PYJ_STRING,
    PYJ_ARRAY,
    PYJ_OBJECT
} pyj_kind;

typedef struct pyj_val pyj_val;

typedef struct pyj_kv {
    char *key;
    size_t key_len;
    pyj_val *val;
} pyj_kv;

struct pyj_val {
    pyj_kind kind;
    union {
        bool bval;
        int64_t ival;
        double fval;
        struct {
            char *ptr;
            size_t len;
        } sval;
        struct {
            pyj_val **items;
            size_t len;
            size_t cap;
        } arr;
        struct {
            pyj_kv *entries;
            size_t len;
            size_t cap;
        } obj;
    } u;
};

pyj_val *pyj_null(void);
pyj_val *pyj_bool(bool b);
pyj_val *pyj_int(int64_t v);
pyj_val *pyj_float(double v);
pyj_val *pyj_str(const char *s);
pyj_val *pyj_strn(const char *s, size_t len);
pyj_val *pyj_array(void);
pyj_val *pyj_object(void);

int pyj_array_push(pyj_val *arr, pyj_val *item);
/* Looks at every key, so filling an object with n keys takes n * n steps: for thousands, find the place with a ck_map. */
int pyj_object_set(pyj_val *obj, const char *key, pyj_val *val);
bool pyj_object_del(pyj_val *obj, const char *key); /* and frees its value; the others keep their order. false: not there */
void pyj_free(pyj_val *v);

int pyj_dumps_buf(pyj_buf *out, const pyj_val *v, int indent);
char *pyj_dumps(const pyj_val *v, int indent);
char *pyj_dumps_utf8(const pyj_val *v, int indent);

#ifdef __cplusplus
}
#endif

#endif /* CKIT_PYJSON_H */
