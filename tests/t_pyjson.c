#include "ctest.h"
#include "pyjson.h"

#include <math.h>
#include <stdlib.h>

static void check_repr(double v, const char *expected) {
    char buf[64];
    int n = pyj_repr_double(v, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK_EQ_STR(buf, expected);
}

static void check_gfmt(double v, const char *expected) {
    char buf[64];
    int n = pyj_gformat(v, buf, sizeof(buf));
    CHECK(n > 0);
    CHECK_EQ_STR(buf, expected);
}

CTEST_SUITE("pyjson") {
    CTEST("pyj_repr_double matches Python") {
        check_repr(0.0, "0.0");
        check_repr(-0.0, "-0.0");
        check_repr(1.0, "1.0");
        check_repr(-42.0, "-42.0");
        check_repr(0.1, "0.1");
        check_repr(0.2, "0.2");
        check_repr(0.3, "0.3");
        check_repr(0.1 + 0.2, "0.30000000000000004");
        check_repr(1e-4, "0.0001");
        check_repr(1e-5, "1e-05");
        check_repr(1.25e-5, "1.25e-05");
        check_repr(1e15, "1000000000000000.0");
        check_repr(1e16, "1e+16");
        check_repr(1.5e16, "1.5e+16");
        check_repr(NAN, "nan");
        check_repr(INFINITY, "inf");
        check_repr(-INFINITY, "-inf");
    }

    CTEST("pyj_round and pyj_gformat") {
        CHECK_NEAR(pyj_round(3.14159, 2), 3.14, 1e-12);
        CHECK_NEAR(pyj_round(12.0, 0), 12.0, 1e-12);
        CHECK(isnan(pyj_round(NAN, 2)));
        CHECK(isinf(pyj_round(INFINITY, 2)));

        check_gfmt(0.0, "0");
        check_gfmt(12.3000, "12.3");
        check_gfmt(12.0, "12");
        check_gfmt(0.0001234567, "0.000123457");
        check_gfmt(1e-5, "1e-05");
        check_gfmt(1500000.0, "1.5e+06");
    }

    CTEST("pyj_quote ensure_ascii and surrogates") {
        pyj_buf b;
        pyj_buf_init(&b);
        const char *sample = "a\"b\\c\n\t\x01 caf\xc3\xa9 \xf0\x9f\x98\x80";
        CHECK_EQ_INT(pyj_quote(&b, sample, strlen(sample)), 0);
        CHECK_EQ_STR(b.data, "\"a\\\"b\\\\c\\n\\t\\u0001 caf\\u00e9 \\ud83d\\ude00\"");
        pyj_buf_free(&b);
    }

    CTEST("pyj_dumps compact and indented") {
        pyj_val *root = pyj_object();
        pyj_val *arr = pyj_array();
        pyj_array_push(arr, pyj_int(1));
        pyj_array_push(arr, pyj_float(1e-5));
        pyj_array_push(arr, pyj_bool(true));
        pyj_array_push(arr, pyj_null());
        pyj_object_set(root, "items", arr);
        pyj_object_set(root, "inf", pyj_float(INFINITY));
        pyj_object_set(root, "empty", pyj_array());
        pyj_object_set(root, "name", pyj_str("caf\xc3\xa9"));

        char *compact = pyj_dumps(root, -1);
        CHECK(compact != NULL);
        CHECK_EQ_STR(compact,
            "{\"items\": [1, 1e-05, true, null], \"inf\": Infinity, \"empty\": [], \"name\": \"caf\\u00e9\"}");
        free(compact);

        char *pretty = pyj_dumps(root, 2);
        CHECK(pretty != NULL);
        CHECK_EQ_STR(pretty,
            "{\n"
            "  \"items\": [\n"
            "    1,\n"
            "    1e-05,\n"
            "    true,\n"
            "    null\n"
            "  ],\n"
            "  \"inf\": Infinity,\n"
            "  \"empty\": [],\n"
            "  \"name\": \"caf\\u00e9\"\n"
            "}");
        free(pretty);
        pyj_free(root);
    }
    CTEST("text as it is, and a key taken out") {
        pyj_val *o = pyj_object();
        pyj_object_set(o, "n\xc3\xa9", pyj_strn("\xe3\x81\x82\xf0\x9f\x98\x80\x7f\n\x01\"\xff", 12));
        pyj_object_set(o, "b", pyj_int(2)), pyj_object_set(o, "c", pyj_int(3));
        char *a = pyj_dumps(o, -1), *b = pyj_dumps_utf8(o, -1);
        CHECK_EQ_STR(a, "{\"n\\u00e9\": \"\\u3042\\ud83d\\ude00\\u007f\\n\\u0001\\\"\\u00ff\", \"b\": 2, \"c\": 3}");
        CHECK_EQ_STR(b, "{\"n\xc3\xa9\": \"\xe3\x81\x82\xf0\x9f\x98\x80\x7f\\n\\u0001\\\"\xc3\xbf\", \"b\": 2, \"c\": 3}");
        free(a), free(b);
        CHECK(pyj_object_del(o, "b") && !pyj_object_del(o, "b") && pyj_object_del(o, "n\xc3\xa9"));
        a = pyj_dumps(o, -1);
        CHECK_EQ_STR(a, "{\"c\": 3}");
        free(a);
        CHECK(pyj_object_del(o, "c"));
        a = pyj_dumps(o, -1);
        CHECK_EQ_STR(a, "{}");
        free(a), pyj_free(o);
    }
}

CTEST_MAIN()
