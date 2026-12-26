/* cktokens.c - see cktokens.h. */
#include "cktokens.h"

#include <stdlib.h>
#include <string.h>

#include "ckjson.h"
#include "ckmap.h"
#include "ckpath.h"

/* cktokens_tables.c */
extern const uint32_t ck_tok_otherRanges[], ck_tok_punctRanges[], ck_tok_markNonspacingRanges[];
extern const size_t ck_tok_otherRanges_len, ck_tok_punctRanges_len, ck_tok_markNonspacingRanges_len;
extern const uint32_t ck_tok_nfdKeys[], ck_tok_nfdOffs[], ck_tok_nfdData[];
extern const uint32_t ck_tok_lowerKeys[], ck_tok_lowerOffs[], ck_tok_lowerData[];
extern const size_t ck_tok_nfdKeys_len, ck_tok_lowerKeys_len;

typedef struct {
    char *content;
    size_t len;
    int32_t id;
    bool lstrip, rstrip;
} added_token;

struct ck_words {
    ck_map vocab;
    int32_t unk, cls, sep, pad;
    size_t max_chars_per_word;
    added_token *added;
    size_t nadded;
};

/* ---------------------------------------------------------------- code points */

typedef struct {
    uint32_t *v;
    size_t n, cap;
} cps_t;

static void cp_push(cps_t *c, uint32_t cp) {
    if (c->n == c->cap) {
        c->cap = c->cap ? c->cap * 2 : 64;
        c->v = ck_realloc(c->v, c->cap * sizeof(uint32_t));
    }
    c->v[c->n++] = cp;
}

static void ids_push(ck_ids *t, int32_t id) {
    if (t->n == t->cap) {
        t->cap = t->cap ? t->cap * 2 : 64;
        t->v = ck_realloc(t->v, t->cap * sizeof(int32_t));
    }
    t->v[t->n++] = id;
}

void ck_ids_free(ck_ids *t) {
    free(t->v);
    memset(t, 0, sizeof *t);
}

/* One code point from s[*i..n); invalid bytes read as U+FFFD (which BERT drops). */
static uint32_t next_cp(const unsigned char *s, size_t n, size_t *i) {
    unsigned char b = s[*i];
    size_t need;
    uint32_t cp, min;
    if (b < 0x80) {
        (*i)++;
        return b;
    } else if ((b & 0xE0) == 0xC0) {
        need = 1, cp = b & 0x1F, min = 0x80;
    } else if ((b & 0xF0) == 0xE0) {
        need = 2, cp = b & 0x0F, min = 0x800;
    } else if ((b & 0xF8) == 0xF0) {
        need = 3, cp = b & 0x07, min = 0x10000;
    } else {
        (*i)++;
        return 0xFFFD;
    }
    if (n - *i <= need) {   /* cut off at the end */
        (*i)++;
        return 0xFFFD;
    }
    for (size_t k = 1; k <= need; k++) {
        if ((s[*i + k] & 0xC0) != 0x80) {
            (*i)++;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[*i + k] & 0x3F);
    }
    if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        (*i)++;
        return 0xFFFD;
    }
    *i += need + 1;
    return cp;
}

static void put_utf8(ck_text *out, uint32_t cp) {
    char b[4];
    size_t n;
    if (cp < 0x80) {
        b[0] = (char)cp, n = 1;
    } else if (cp < 0x800) {
        b[0] = (char)(0xC0 | cp >> 6), b[1] = (char)(0x80 | (cp & 0x3F)), n = 2;
    } else if (cp < 0x10000) {
        b[0] = (char)(0xE0 | cp >> 12), b[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (char)(0x80 | (cp & 0x3F)), n = 3;
    } else {
        b[0] = (char)(0xF0 | cp >> 18), b[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        b[2] = (char)(0x80 | ((cp >> 6) & 0x3F)), b[3] = (char)(0x80 | (cp & 0x3F)), n = 4;
    }
    ck_addn(out, b, n);
}

/* r is a flat [a0, b0, a1, b1, ...] list of sorted inclusive ranges. */
static bool in_ranges(const uint32_t *r, size_t len, uint32_t cp) {
    long lo = 0, hi = (long)(len / 2) - 1;
    while (lo <= hi) {
        long mid = (lo + hi) >> 1;
        if (cp < r[2 * mid]) hi = mid - 1;
        else if (cp > r[2 * mid + 1]) lo = mid + 1;
        else return true;
    }
    return false;
}

static bool lookup_map(const uint32_t *keys, size_t nkeys, const uint32_t *offs, const uint32_t *data,
                       uint32_t cp, cps_t *dst) {
    size_t lo = 0, hi = nkeys;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (keys[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    if (lo < nkeys && keys[lo] == cp) {
        for (uint32_t k = offs[lo]; k < offs[lo + 1]; k++) cp_push(dst, data[k]);
        return true;
    }
    return false;
}

static bool is_white_space(uint32_t cp) {
    /* Unicode White_Space (Rust char::is_whitespace) */
    return (cp >= 0x09 && cp <= 0x0D) || cp == 0x20 || cp == 0x85 || cp == 0xA0 || cp == 0x1680 ||
           (cp >= 0x2000 && cp <= 0x200A) || cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
           cp == 0x205F || cp == 0x3000;
}

static bool is_bert_control(uint32_t cp) {
    if (cp == 9 || cp == 10 || cp == 13) return false;
    return in_ranges(ck_tok_otherRanges, ck_tok_otherRanges_len, cp);
}

static bool is_bert_punct(uint32_t cp) {
    return (cp >= 33 && cp <= 47) || (cp >= 58 && cp <= 64) || (cp >= 91 && cp <= 96) ||
           (cp >= 123 && cp <= 126) || in_ranges(ck_tok_punctRanges, ck_tok_punctRanges_len, cp);
}

static bool is_chinese_char(uint32_t cp) {
    return (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF) ||
           (cp >= 0x20000 && cp <= 0x2A6DF) || (cp >= 0x2A700 && cp <= 0x2B73F) ||
           (cp >= 0x2B740 && cp <= 0x2B81F) || (cp >= 0x2B920 && cp <= 0x2CEAF) ||
           (cp >= 0xF900 && cp <= 0xFAFF) || (cp >= 0x2F800 && cp <= 0x2FA1F);
}

static void nfd_into(uint32_t cp, cps_t *dst) {
    if (cp >= 0xAC00 && cp <= 0xD7A3) {
        /* Hangul syllable: algorithmic decomposition into jamo */
        uint32_t s = cp - 0xAC00;
        cp_push(dst, 0x1100 + s / 588);
        cp_push(dst, 0x1161 + (s % 588) / 28);
        if (s % 28) cp_push(dst, 0x11A7 + s % 28);
    } else if (!lookup_map(ck_tok_nfdKeys, ck_tok_nfdKeys_len, ck_tok_nfdOffs, ck_tok_nfdData, cp, dst)) {
        cp_push(dst, cp);
    }
}

static void lower_into(uint32_t cp, cps_t *dst) {
    if (cp < 128) cp_push(dst, cp >= 65 && cp <= 90 ? cp + 32 : cp);
    else if (!lookup_map(ck_tok_lowerKeys, ck_tok_lowerKeys_len, ck_tok_lowerOffs, ck_tok_lowerData, cp, dst))
        cp_push(dst, cp);
}

/* ---------------------------------------------------------------- loading */

static bool vocab_id(const ck_words *t, const char *tok, int32_t *id) {
    int64_t v;
    if (!ck_map_get(&t->vocab, tok, &v)) return false;
    *id = (int32_t)v;
    return true;
}

static void add_token(ck_words *t, const char *content, int32_t id, bool lstrip, bool rstrip) {
    t->added = ck_realloc(t->added, (t->nadded + 1) * sizeof(added_token));
    t->added[t->nadded++] = (added_token){ck_strdup(content), strlen(content), id, lstrip, rstrip};
}

ck_words *ck_words_load(const char *dir) {
    char *path = ck_join(dir, "vocab.txt");
    size_t len;
    char *text = ck_read_file(path, &len);
    if (!text) {
        ck_fail("The word list of the search model is missing: %s", path);
        free(path);
        return NULL;
    }
    free(path);
    ck_words *t = ck_calloc(1, sizeof *t);
    int32_t id = 0;
    char *line = text, *end = text + len;
    while (line < end) {
        char *nl = memchr(line, '\n', (size_t)(end - line));
        char *stop = nl ? nl : end;
        if (stop > line && stop[-1] == '\r') stop--;
        char *w = ck_strndup(line, (size_t)(stop - line));
        if (!ck_map_find(&t->vocab, w)) ck_map_set(&t->vocab, w, id);
        free(w);
        id++;
        if (!nl) break;
        line = nl + 1;
    }
    free(text);
    const char *need[4] = {"[UNK]", "[CLS]", "[SEP]", "[PAD]"};
    int32_t *slot[4] = {&t->unk, &t->cls, &t->sep, &t->pad};
    for (int k = 0; k < 4; k++) {
        if (!vocab_id(t, need[k], slot[k])) {
            ck_fail("The word list in %s lacks %s", dir, need[k]);
            ck_words_free(t);
            return NULL;
        }
    }
    t->max_chars_per_word = 100;
    char *tj = ck_join(dir, "tokenizer.json");
    if (ck_is_file(tj)) {
        ck_json doc = {0};
        const pyj_val *j = ck_json_read_file(&doc, tj);
        const pyj_val *list = ck_json_get(j, "added_tokens");
        for (size_t i = 0; i < ck_json_len(list); i++) {
            const pyj_val *a = ck_json_at(list, i);
            const char *content = ck_json_str(ck_json_get(a, "content"));
            if (content && ck_json_bool(ck_json_get(a, "special"), true))
                add_token(t, content, (int32_t)ck_json_int(ck_json_get(a, "id"), 0),
                          ck_json_bool(ck_json_get(a, "lstrip"), false), ck_json_bool(ck_json_get(a, "rstrip"), false));
        }
        ck_json_free(&doc);
    }
    free(tj);
    if (t->nadded == 0) {
        const char *specials[5] = {"[PAD]", "[UNK]", "[CLS]", "[SEP]", "[MASK]"};
        for (int k = 0; k < 5; k++) {
            int32_t sid;
            if (vocab_id(t, specials[k], &sid)) add_token(t, specials[k], sid, false, false);
        }
    }
    return t;
}

void ck_words_free(ck_words *t) {
    if (!t) return;
    ck_map_free(&t->vocab);
    for (size_t i = 0; i < t->nadded; i++) free(t->added[i].content);
    free(t->added);
    free(t);
}

int32_t ck_words_pad(const ck_words *t) {
    return t->pad;
}

/* ---------------------------------------------------------------- encoding */

static cps_t bert_normalize(const char *text, size_t n) {
    cps_t out = {0}, tmp = {0};
    size_t i = 0;
    while (i < n) {
        uint32_t cp = next_cp((const unsigned char *)text, n, &i);
        if (cp == 0 || cp == 0xFFFD || is_bert_control(cp)) continue;
        if (is_white_space(cp)) {
            cp_push(&out, 32);
        } else if (is_chinese_char(cp)) {
            cp_push(&out, 32);
            cp_push(&out, cp);
            cp_push(&out, 32);
        } else {
            tmp.n = 0;
            nfd_into(cp, &tmp);
            for (size_t k = 0; k < tmp.n; k++)
                if (!in_ranges(ck_tok_markNonspacingRanges, ck_tok_markNonspacingRanges_len, tmp.v[k]))
                    lower_into(tmp.v[k], &out);
        }
    }
    free(tmp.v);
    return out;
}

static void word_piece(const ck_words *t, const uint32_t *word, size_t n, ck_ids *dst) {
    if (n > t->max_chars_per_word) {
        ids_push(dst, t->unk);
        return;
    }
    ck_ids pieces = {0};
    ck_text sub = {0};
    size_t start = 0;
    while (start < n) {
        size_t stop = n;
        int64_t found = -1;
        while (start < stop) {
            ck_text_clear(&sub);
            if (start > 0) ck_add(&sub, "##");
            for (size_t k = start; k < stop; k++) put_utf8(&sub, word[k]);
            if (ck_map_get(&t->vocab, ck_cstr(&sub), &found)) break;
            found = -1;
            stop--;
        }
        if (found < 0) {
            ids_push(dst, t->unk);
            ck_ids_free(&pieces);
            ck_text_free(&sub);
            return;
        }
        ids_push(&pieces, (int32_t)found);
        start = stop;
    }
    for (size_t k = 0; k < pieces.n; k++) ids_push(dst, pieces.v[k]);
    ck_ids_free(&pieces);
    ck_text_free(&sub);
}

static void encode_piece(const ck_words *t, const char *text, size_t n, ck_ids *dst) {
    cps_t cps = bert_normalize(text, n);
    size_t i = 0;
    while (i < cps.n) {
        uint32_t c = cps.v[i];
        if (is_white_space(c)) {
            i++;
        } else if (is_bert_punct(c)) {
            word_piece(t, &cps.v[i], 1, dst);
            i++;
        } else {
            size_t j = i;
            while (j < cps.n && !is_white_space(cps.v[j]) && !is_bert_punct(cps.v[j])) j++;
            word_piece(t, &cps.v[i], j - i, dst);
            i = j;
        }
    }
    free(cps.v);
}

static bool is_ascii_ws(char c) {
    /* Nim's strutils.Whitespace */
    return c == ' ' || c == '\t' || c == '\v' || c == '\r' || c == '\n' || c == '\f';
}

/* Splits out literal special tokens, longest first, honouring lstrip/rstrip. */
static void encode_text(const ck_words *t, const char *text, ck_ids *ids) {
    size_t n = strlen(text);
    if (t->nadded == 0 || (!memchr(text, '<', n) && !memchr(text, '[', n))) {
        encode_piece(t, text, n, ids);
        return;
    }
    size_t i = 0, start = 0;
    while (i < n) {
        long best = -1;
        for (size_t k = 0; k < t->nadded; k++) {
            const added_token *a = &t->added[k];
            if (a->len <= n - i && memcmp(text + i, a->content, a->len) == 0 &&
                (best < 0 || a->len > t->added[best].len))
                best = (long)k;
        }
        if (best < 0) {
            i++;
            continue;
        }
        const added_token *a = &t->added[best];
        size_t s = i, e = i + a->len;
        if (a->lstrip)
            while (s > start && is_ascii_ws(text[s - 1])) s--;
        if (a->rstrip)
            while (e < n && is_ascii_ws(text[e])) e++;
        if (s > start) encode_piece(t, text + start, s - start, ids);
        ids_push(ids, a->id);
        i = e;
        start = e;
    }
    if (start < n) encode_piece(t, text + start, n - start, ids);
}

ck_ids ck_words_ids(const ck_words *t, const char *text, size_t max_length) {
    ck_ids ids = {0}, out = {0};
    encode_text(t, text, &ids);
    if (max_length < 2) max_length = 2;
    if (ids.n > max_length - 2) ids.n = max_length - 2;
    ids_push(&out, t->cls);
    for (size_t k = 0; k < ids.n; k++) ids_push(&out, ids.v[k]);
    ids_push(&out, t->sep);
    ck_ids_free(&ids);
    return out;
}

ck_ids ck_words_ids_with(const ck_words *t, const char *before, const char *text, size_t max_length) {
    char *q = ck_format("%s%s", before ? before : "", text);
    ck_ids out = ck_words_ids(t, q, max_length);
    free(q);
    return out;
}
