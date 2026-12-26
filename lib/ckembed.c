/* ckembed.c - see ckembed.h. */
#include "ckembed.h"

#include "ckpath.h"
#include "cksort.h"
#include "cktokens.h"
#include "ort.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

struct ck_embed {
    ort_session *s;
    ck_words *words;
    char *question, *output;
    size_t max, batch;
};

static const ck_embed_how plain;
static char *file_of(const char *folder, const char *other, const char *name) { return ck_join(other ? other : folder, name); }
static bool there(char *path) { /* takes path over */
    bool ok = ck_is_file(path);
    if (!ok) ck_fail("Search by meaning is off: %s is missing", path);
    free(path);
    return ok;
}
bool ck_embed_there(const char *folder, const ck_embed_how *how) {
    if (!how) how = &plain;
    return there(ck_join(folder, how->model ? how->model : "arctic_embed.onnx")) && there(file_of(folder, how->words, "vocab.txt")) &&
           there(file_of(folder, how->runtime, "onnxruntime.dll"));
}
ck_embed *ck_embed_open(const char *folder, const ck_embed_how *how) {
    if (!how) how = &plain;
    if (!ck_embed_there(folder, how)) return NULL;
    ck_embed *e = ck_calloc(1, sizeof *e);
    char *file = ck_join(folder, how->model ? how->model : "arctic_embed.onnx"), *file16 = how->model16 ? ck_join(folder, how->model16) : NULL;
    e->question = ck_strdup(how->question ? how->question : CK_ARCTIC_QUESTION);
    e->output = ck_strdup(how->output ? how->output : "embedding");
    e->max = how->max ? how->max : 512, e->batch = how->batch ? how->batch : 8;
    ort_set_dll_dir(how->runtime ? how->runtime : folder);
    ort_session_config c = ort_session_config_default();
    c.fp32_path = file, c.fp16_path = file16, c.use_cuda = how->gpu, c.optimized_dir = how->cache;
    e->words = ck_words_load(how->words ? how->words : folder);
    if (e->words && !(e->s = ort_session_open(&c))) ck_fail("The search model can't be opened: %s", ort_last_error());
    free(file), free(file16);
    if (e->s) return e;
    ck_embed_close(e);
    return NULL;
}
void ck_embed_close(ck_embed *e) {
    if (!e) return;
    if (e->s) ort_session_close(e->s);
    ck_words_free(e->words);
    free(e->question), free(e->output), free(e);
}
const char *ck_embed_device(const ck_embed *e) { return ort_session_device(e->s); }

typedef struct by_len {
    size_t len, at;
} by_len;
static int longer_first(const void *a, const void *b) {
    const by_len *x = a, *y = b;
    return x->len < y->len ? 1 : x->len > y->len ? -1 : x->at < y->at ? -1 : x->at > y->at;
}
/* The n texts at order[], which are of about one length, so that few filling numbers are needed. */
static bool run(ck_embed *e, const ck_ids *ids, const by_len *order, size_t n, float *out, size_t dim) {
    size_t longest = order[0].len ? order[0].len : 1, count = n * longest;
    int64_t *v = ck_alloc(count * sizeof *v), *mask = ck_alloc(count * sizeof *mask), shape[2] = {(int64_t)n, (int64_t)longest};
    for (size_t r = 0; r < n; r++) {
        const ck_ids *t = &ids[order[r].at];
        for (size_t c = 0; c < longest; c++) v[r * longest + c] = c < t->n ? t->v[c] : ck_words_pad(e->words), mask[r * longest + c] = c < t->n;
    }
    const char *names[] = {"input_ids", "attention_mask"}, *outputs[] = {e->output};
    ort_tensor in[2] = {{ORT_TK_INT64, shape, 2, v, count}, {ORT_TK_INT64, shape, 2, mask, count}}, t = {0};
    bool ok = ort_session_run(e->s, names, in, 2, outputs, &t, 1) == 0;
    if (!ok) ck_fail("The search model failed: %s", ort_last_error());
    else {
        ok = t.kind == ORT_TK_FLOAT32 && t.count == n * dim;
        if (!ok) ck_fail("The search model gave %zu numbers for %zu texts, not %zu each", t.count, n, dim);
        for (size_t r = 0; r < n && ok; r++) {
            const float *row = (const float *)t.data + r * dim;
            float *to = out + order[r].at * dim;
            double sum = 0;
            for (size_t k = 0; k < dim; k++) sum += (double)row[k] * row[k];
            float by = sum > 0 ? (float)(1 / sqrt(sum)) : 0;
            for (size_t k = 0; k < dim; k++) to[k] = row[k] * by;
        }
        ort_tensor_free(&t);
    }
    free(v), free(mask);
    return ok;
}
bool ck_embed_texts(ck_embed *e, const char *const *texts, size_t n, bool question, float *out, size_t dim) {
    if (!n) return true;
    ck_ids *ids = ck_alloc(n * sizeof *ids);
    by_len *order = ck_alloc(n * sizeof *order);
    for (size_t i = 0; i < n; i++) {
        ids[i] = ck_words_ids_with(e->words, question ? e->question : "", texts[i], e->max);
        order[i] = (by_len){ids[i].n, i};
    }
    ck_sort(order, n, sizeof *order, longer_first);
    bool ok = true;
    for (size_t at = 0; at < n && ok; at += e->batch) ok = run(e, ids, order + at, n - at < e->batch ? n - at : e->batch, out, dim);
    for (size_t i = 0; i < n; i++) ck_ids_free(&ids[i]);
    free(ids), free(order);
    return ok;
}
