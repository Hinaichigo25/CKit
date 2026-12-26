#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckembed.h"
#include "ckjson.h"
#include "ckmath.h"
#include "ckpath.h"
#include "cktokens.h"

#include <stdlib.h>
#include <string.h>

#define WORDS "tests/fixtures/tokens" /* the word list of arctic-embed-m-v1.5, and what Hugging Face makes of 51 texts */
#define DIR_NAME "tests/bin/tokens_tmp"

static bool same(const ck_ids *got, const pyj_val *want) {
    if (got->n != ck_json_len(want)) return false;
    for (size_t i = 0; i < got->n; i++)
        if (got->v[i] != ck_json_int(ck_json_at(want, i), 0)) return false;
    return true;
}
static bool is(const ck_ids *got, const int32_t *want, size_t n) { return got->n == n && !memcmp(got->v, want, n * sizeof *want); }

CTEST_SUITE("tokens") {
    ck_words *w = ck_words_load(WORDS);
    CTEST("the numbers are Hugging Face's") {
        CHECK(w != NULL);
        ck_json doc = {0};
        const pyj_val *cases = ck_json_get(ck_json_read_file(&doc, WORDS "/cases.json"), "cases");
        CHECK(ck_json_len(cases) > 40);
        for (size_t i = 0; w && i < ck_json_len(cases); i++) {
            const pyj_val *c = ck_json_at(cases, i), *tv = ck_json_get(c, "text");
            ck_text s = {0}; /* one text holds a NUL, which a C text can't: BERT drops it, so the numbers are the same without */
            for (size_t k = 0; k < tv->u.sval.len; k++)
                if (tv->u.sval.ptr[k]) ck_addc(&s, tv->u.sval.ptr[k]);
            ck_ids a = ck_words_ids(w, ck_cstr(&s), 512), q = ck_words_ids_with(w, CK_ARCTIC_QUESTION, ck_cstr(&s), 512);
            bool ok = same(&a, ck_json_get(c, "ids")) && same(&q, ck_json_get(c, "question"));
            if (!ok) printf("  text %zu differs\n", i);
            CHECK(ok);
            ck_ids_free(&a), ck_ids_free(&q), ck_text_free(&s);
        }
        ck_json_free(&doc);
    }
    CTEST("broken UTF-8, nothing, and the limit") {
        const char *bad[] = {"", "\xff", "\xe2\x82", "\xf0\x9f", "\xc3", "\xed\xa0\x80"};
        for (size_t i = 0; w && i < sizeof bad / sizeof *bad; i++) {
            ck_ids a = ck_words_ids(w, bad[i], 512);
            CHECK_EQ_INT((int)a.n, 2); /* [CLS] [SEP] */
            ck_ids_free(&a);
        }
        if (w) {
            ck_ids a = ck_words_ids(w, "storm\xe2\x82", 512), b = ck_words_ids(w, "storm", 512), c = ck_words_ids_with(w, NULL, "storm", 512);
            CHECK(is(&a, b.v, b.n) && is(&c, b.v, b.n) && b.n == 3);
            ck_ids_free(&a), ck_ids_free(&b), ck_ids_free(&c);
            a = ck_words_ids(w, "one two three four five six seven", 5);
            CHECK_EQ_INT((int)a.n, 5);
            CHECK_EQ_INT(a.v[0], 101);
            CHECK_EQ_INT(a.v[4], 102);
            ck_ids_free(&a);
            a = ck_words_ids(w, "one two", 0); /* never less than [CLS] [SEP] */
            CHECK_EQ_INT((int)a.n, 2);
            ck_ids_free(&a);
            CHECK_EQ_INT(ck_words_pad(w), 0);
        }
    }
    ck_words_free(w);
    CTEST("a small word list of our own") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME));
        const char *list = "[PAD]\r\n[UNK]\r\n[CLS]\r\n[SEP]\r\nsea\r\n##s\r\nstorm\r\n!\r\n\xe6\xb5\xb7\r\ncafe";
        CHECK(ck_write_file(DIR_NAME "/vocab.txt", list, strlen(list)));
        ck_words *t = ck_words_load(DIR_NAME);
        CHECK(t != NULL);
        if (t) {
            ck_ids a = ck_words_ids(t, "  SEAS, Storm!\xe6\xb5\xb7\xe6\xb5\xb7 Caf\xc3\xa9 [SEP]", 64);
            const int32_t want[] = {2, 4, 5, 1, 6, 7, 8, 8, 9, 3, 3};
            CHECK(is(&a, want, sizeof want / sizeof *want));
            ck_ids_free(&a);
            CHECK_EQ_INT(ck_words_pad(t), 0);
        }
        ck_words_free(t);
        ck_words_free(NULL);
    }
    CTEST("a missing or unfinished word list says so") {
        CHECK(ck_words_load(DIR_NAME "/nowhere") == NULL);
        CHECK(strstr(ck_error(), "vocab.txt") != NULL);
        CHECK(ck_write_file(DIR_NAME "/vocab.txt", "[UNK]\n[CLS]\n[SEP]\n", 18));
        CHECK(ck_words_load(DIR_NAME) == NULL);
        CHECK(strstr(ck_error(), "[PAD]") != NULL);
        CHECK(!ck_embed_there(DIR_NAME, NULL));
        CHECK(strstr(ck_error(), "arctic_embed.onnx") != NULL);
        CHECK(ck_embed_open(DIR_NAME, &(ck_embed_how){.model = "other.onnx"}) == NULL);
        CHECK(strstr(ck_error(), "other.onnx") != NULL);
        ck_embed_close(NULL);
        ck_remove_tree(DIR_NAME);
    }
    CTEST("the model itself, if CKIT_EMBED_DIR names its folder") {
        const char *dir = getenv("CKIT_EMBED_DIR");
        if (!dir || !ck_embed_there(dir, NULL)) {
            CTEST_SKIP("CKIT_EMBED_DIR is not set to a folder with arctic_embed.onnx, vocab.txt and onnxruntime.dll");
        } else {
            ck_embed *e = ck_embed_open(dir, NULL);
            CHECK(e != NULL);
            if (!e) printf("  %s\n", ck_error());
            const char *texts[] = {"A storm at sea", "", "Heavy weather on the ocean, with high waves and a strong wind that went on for days and days",
                                   "How to bake bread", "a storm at sea", "x", "y", "z", "one more than a batch"};
            enum { N = 9, D = CK_ARCTIC_DIM };
            float *v = ck_calloc(N * D, sizeof *v), *q = ck_calloc(D, sizeof *q), *one = ck_calloc(D, sizeof *one);
            if (e) {
                CHECK(ck_embed_texts(e, texts, N, false, v, D));
                for (int i = 0; i < N; i++) CHECK_NEAR(ck_dotf(v + i * D, v + i * D, D), 1, 1e-4);
                CHECK(ck_dotf(v, v + 2 * D, D) > ck_dotf(v, v + 3 * D, D) + 0.1f); /* the sea is closer to the ocean than to bread */
                CHECK_NEAR(ck_dotf(v, v + 4 * D, D), 1, 1e-4);                      /* capitals don't count */
                CHECK(ck_embed_texts(e, texts, 1, false, one, D));                  /* alone gives what it gives among others */
                CHECK(ck_dotf(v, one, D) > 0.9999f);
                CHECK(ck_embed_texts(e, texts, 1, true, q, D)); /* a question is another text */
                CHECK(ck_dotf(v, q, D) < 0.999f);
                CHECK(ck_embed_texts(e, texts, 0, false, NULL, D));
                CHECK(!ck_embed_texts(e, texts, 2, false, v, D + 1));
                CHECK(strstr(ck_error(), "numbers") != NULL);
                CHECK(ck_embed_device(e)[0] != 0);
            }
            free(v), free(q), free(one);
            ck_embed_close(e);
        }
    }
}
CTEST_MAIN()
