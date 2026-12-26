/* ckjson.h - reads JSON. It accepts what Python's json.loads accepts, NaN and Infinity included, and gives
   pyjson's values, so pyj_dumps can write them out again.

       ck_json d = {0};
       const pyj_val *v = ck_json_read_file(&d, "prices.json");
       if (!v) printf("%s\n", d.error);
       double p = ck_json_num(ck_json_get(v, "price"), 0);
       ck_json_free(&d);

   All of a document lives in one ck_json and is freed with it, so never give its values to pyj_free or add to
   them. ck_json_copy makes an ordinary pyjson value for that. The text is not needed after reading.

   Where it differs from Python: whole numbers past 64 bits become floats, half a surrogate pair becomes U+FFFD,
   a byte order mark is skipped, and more than 512 levels are an error. UTF-8 is passed on without checking. */
#ifndef CKIT_CKJSON_H
#define CKIT_CKJSON_H

#include "base.h"
#include "pyjson.h"

typedef struct {
    ck_arena mem;
    char error[1024]; /* why reading gave NULL, with the line and column */
} ck_json;

/* The document, or NULL. Reading again with the same ck_json drops the document before and reuses its memory. */
const pyj_val *ck_json_read(ck_json *d, const char *text, size_t len);
const pyj_val *ck_json_read_file(ck_json *d, const char *path);
/* The first whole object inside other text, such as a model's answer with words or ``` around it. */
const pyj_val *ck_json_find(ck_json *d, const char *text, size_t len);
void ck_json_free(ck_json *d);
pyj_val *ck_json_copy(const pyj_val *v); /* yours to change, put in another value, and pyj_free */

/* Looking things up. Every one takes NULL, so lookups can be chained without checking each step. */
const pyj_val *ck_json_get(const pyj_val *obj, const char *key); /* NULL if missing; looks at each key in turn */
size_t ck_json_len(const pyj_val *v);                            /* of an array or object; 0 for anything else */
const pyj_val *ck_json_at(const pyj_val *v, size_t i);           /* the i-th value of an array or object, or NULL */
const char *ck_json_key(const pyj_val *obj, size_t i);           /* the i-th key, or NULL */
const char *ck_json_str(const pyj_val *v);                       /* NULL unless it is text */
double ck_json_num(const pyj_val *v, double otherwise);
int64_t ck_json_int(const pyj_val *v, int64_t otherwise);        /* 2.9 gives 2 */
bool ck_json_bool(const pyj_val *v, bool otherwise);
bool ck_json_is_null(const pyj_val *v);                          /* null, or missing */

#endif
