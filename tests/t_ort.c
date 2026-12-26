#include "ctest.h"
#include "ckpath.h"
#include "ort.h"

#include <math.h>
#include <stdint.h>
#include <string.h>

#ifndef CKIT_ORT_DLL_DIR
#define CKIT_ORT_DLL_DIR "native/onnxruntime/lib"
#endif

static uint32_t f32_bits(float f) {
    uint32_t u = 0;
    memcpy(&u, &f, sizeof(u));
    return u;
}

#define FIX "tests/fixtures/ort/"
#define TMP "tests/bin/ort_tmp"
#define KEEP TMP "/keep"

/* What the model at path makes of three rows, with the folder KEEP or without one */
static bool answers(const char *path, const char *keep, ort_optimize how, float out[12]) {
    float x[3 * 16];
    for (int i = 0; i < 48; i++) x[i] = (float)(i % 7) - 3;
    int64_t shape[2] = {3, 16};
    ort_session_config cfg = ort_session_config_default();
    cfg.fp32_path = path, cfg.optimized_dir = keep, cfg.optimize = how;
    ort_session *s = ort_session_open(&cfg);
    if (!s) return printf("  %s\n", ort_last_error()), false;
    ort_tensor in = {ORT_TK_FLOAT32, shape, 2, x, 48}, y = {0};
    bool ok = ort_session_run(s, (const char *[]){"x"}, &in, 1, (const char *[]){"y"}, &y, 1) == 0 && y.count == 12;
    if (ok) memcpy(out, y.data, 12 * sizeof *out), ort_tensor_free(&y);
    ok = ok && !strcmp(ort_session_path(s), path);
    ort_session_close(s);
    return ok;
}
static int said;
static void quiet(int level, const char *msg, void *ctx) { (void)msg, (void)ctx, said += level > 0; }
/* The only copy in KEEP: its folder (caller frees), or NULL if there is not exactly one. *t: when it was made */
static char *copy(int64_t *t) {
    ck_files f = {0};
    ck_list_folder(&f, KEEP);
    char *one = f.n == 1 ? ck_strdup(f.v[0].path) : NULL, *list = one ? ck_join(one, "made_from.txt") : NULL;
    *t = list ? ck_file_time(list) : -1;
    ck_files_free(&f), free(list);
    return one;
}
static bool put(const char *folder, const char *name, const char *text) {
    char *p = ck_join(folder, name);
    bool ok = ck_write_file(p, text, strlen(text));
    free(p);
    return ok;
}

CTEST_SUITE("ort") {
    CTEST("half_to_float handles normals, subnormals, inf, nan") {
        CHECK_EQ_INT(f32_bits(ort_half_to_float(0x0000u)), 0x00000000u);
        CHECK_EQ_INT(f32_bits(ort_half_to_float(0x8000u)), 0x80000000u);
        CHECK_NEAR(ort_half_to_float(0x3C00u), 1.0, 1e-7);
        CHECK_NEAR(ort_half_to_float(0xBC00u), -1.0, 1e-7);
        CHECK_NEAR(ort_half_to_float(0x3555u), 0.33325195, 1e-6);

        /* smallest positive subnormal: 2^-24 */
        CHECK_NEAR(ort_half_to_float(0x0001u), ldexpf(1.0f, -24), 1e-12);

        float inf_p = ort_half_to_float(0x7C00u);
        float inf_n = ort_half_to_float(0xFC00u);
        float nan_v = ort_half_to_float(0x7E00u);
        CHECK(isinf(inf_p) && !signbit(inf_p));
        CHECK(isinf(inf_n) && signbit(inf_n));
        CHECK(isnan(nan_v));

        uint16_t src[3] = {0x3C00u, 0x4000u, 0xC000u};
        float dst[3] = {0};
        ort_half_to_float_array(src, dst, 3);
        CHECK_NEAR(dst[0], 1.0, 1e-7);
        CHECK_NEAR(dst[1], 2.0, 1e-7);
        CHECK_NEAR(dst[2], -2.0, 1e-7);
    }

    CTEST("loads onnxruntime.dll and reports version 1.32.0") {
        ort_set_dll_dir(CKIT_ORT_DLL_DIR);
        const char *ver = ort_version_string();
        if (!ver) {
            printf("  ort_last_error: %s\n", ort_last_error());
        }
        CHECK(ver != NULL);
        CHECK_EQ_STR(ver, "1.32.0");
    }

    CTEST("missing model path returns NULL with error") {
        ort_set_dll_dir(CKIT_ORT_DLL_DIR);
        ort_session_config cfg = ort_session_config_default();
        cfg.fp32_path = "tests/nonexistent_model.onnx";
        ort_session *s = ort_session_open(&cfg);
        CHECK(s == NULL);
        CHECK(ort_last_error()[0] != '\0');
        cfg.optimized_dir = KEEP;
        CHECK(!ort_session_open(&cfg) && !ck_is_dir(KEEP));
    }

    CTEST("the optimised copy: the same answers, and made anew when anything changed") {
        ort_set_dll_dir(CKIT_ORT_DLL_DIR);
        static const char *const models[] = {"inside.onnx", "outside.onnx"}; /* the second has its weights in outside.data */
        for (int m = 0; m < 2; m++) {
            ck_remove_tree(TMP);
            CHECK(ck_make_dirs(TMP));
            char *model = ck_join(TMP, models[m]), *fix = ck_join(FIX, models[m]);
            const char *weights = TMP "/outside.data";
            CHECK(ck_copy_file(fix, model) && ck_copy_file(FIX "outside.data", weights));
            float want[12], got[12];
            int64_t t1, t2;
            CHECK(answers(model, NULL, ORT_OPT_ALL, want));
            CHECK(answers(model, NULL, ORT_OPT_NONE, got));
            for (int i = 0; i < 12; i++) CHECK_NEAR(got[i], want[i], 1e-4);
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want));
            char *c = copy(&t1);
            CHECK(c != NULL);
            if (!c) return;
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want));
            free(c), c = copy(&t2);
            CHECK(c && t1 == t2); /* used, not made again */

            /* it is the copy that is opened: with a file in it that is no model, it is not used, and not tried again */
            char *opened = ck_join(c, "model.onnx"), *list = ck_join(c, "made_from.txt");
            int64_t size = ck_file_size(opened);
            char *junk = ck_calloc((size_t)size + 1, 1);
            CHECK(ck_write_file(opened, junk, (size_t)size));
            ort_set_logger(quiet, NULL);
            said = 0;
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want) && said == 1 && !ck_is_file(opened));
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want) && said == 1 && !ck_is_file(opened));
            ort_set_logger(NULL, NULL);
            char *text = ck_read_file(list, NULL);
            CHECK(text && ck_starts(text, "bad 1, ONNX Runtime 1.32.0, "));

            /* another ONNX Runtime made it */
            char *older = ck_replace(text, "1.32.0", "1.31.0");
            CHECK(put(c, "made_from.txt", older));
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want) && ck_is_file(opened));
            free(older), free(text), free(list), free(junk);
            /* cut short, or a part of it gone */
            CHECK(put(c, "model.onnx", "x"));
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, want, sizeof want) && ck_file_size(opened) == size);
            CHECK(ck_remove(opened) && answers(model, KEEP, ORT_OPT_ALL, got) && ck_file_size(opened) == size);
            free(opened), free(c);

            /* other weights: with them the answers are others */
            const char *held = m ? weights : model;
            size_t len;
            char *bytes = ck_read_file(held, &len);
            for (size_t i = m ? 0 : 400; i < (m ? len : 3000); i++) bytes[i] ^= i % 4 == 2 ? 1 : 0;
            CHECK(ck_write_file(held, bytes, len));
            free(bytes);
            float other[12];
            CHECK(answers(model, NULL, ORT_OPT_ALL, other) && memcmp(other, want, sizeof want));
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, other, sizeof other));
            CHECK(answers(model, KEEP, ORT_OPT_ALL, got) && !memcmp(got, other, sizeof other));
            c = copy(&t2);
            CHECK(c != NULL); /* in place of the old one */
            free(c);
            CHECK(answers(model, KEEP, ORT_OPT_BASIC, got)); /* other options: a copy of their own */
            c = copy(&t2);
            CHECK(c == NULL);
            free(c);

            /* a folder that can't be made is no reason to fail */
            CHECK(ck_write_file(TMP "/file", "", 0));
            CHECK(answers(model, TMP "/file", ORT_OPT_ALL, got) && !memcmp(got, other, sizeof other));
            free(model), free(fix);
        }
        ck_remove_tree(TMP);
    }
}

CTEST_MAIN()
