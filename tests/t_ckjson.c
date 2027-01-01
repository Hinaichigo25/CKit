#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckjson.h"

/* s read and written again, or "error: ..." */
static const char *again(const char *s) {
    static ck_text out;
    ck_json d = {0};
    const pyj_val *v = ck_json_read(&d, s, strlen(s));
    ck_text_clear(&out);
    if (v) {
        char *t = pyj_dumps(v, -1);
        ck_add(&out, t);
        free(t);
    } else ck_addf(&out, "error: %s", d.error);
    ck_json_free(&d);
    return out.p;
}

static const pyj_val *read_json(ck_json *d, const char *s) { return ck_json_read(d, s, strlen(s)); }

CTEST_SUITE("values") {
    CTEST("simple values") {
        CHECK_EQ_STR(again(" null "), "null");
        CHECK_EQ_STR(again("true"), "true");
        CHECK_EQ_STR(again("\t\r\nfalse"), "false");
        CHECK_EQ_STR(again("\"\""), "\"\"");
        CHECK_EQ_STR(again("[]"), "[]");
        CHECK_EQ_STR(again("{ }"), "{}");
        CHECK_EQ_STR(again("[NaN,Infinity,-Infinity]"), "[NaN, Infinity, -Infinity]");
        CHECK_EQ_STR(again("\xEF\xBB\xBF[1]"), "[1]");
        CHECK_EQ_STR(again("{\"a\":[1,{\"b\":null}],\"c\":{}}"), "{\"a\": [1, {\"b\": null}], \"c\": {}}");
    }
    CTEST("numbers") {
        CHECK_EQ_STR(again("[0,-0,7,-12]"), "[0, 0, 7, -12]");
        CHECK_EQ_STR(again("[0.0,-0.0,1.0,1e0,1E+2,1e-2,0.00012,10.50]"), "[0.0, -0.0, 1.0, 1.0, 100.0, 0.01, 0.00012, 10.5]");
        CHECK_EQ_STR(again("[999999999999999999,9223372036854775807,-9223372036854775808]"), "[999999999999999999, 9223372036854775807, -9223372036854775808]");
        CHECK_EQ_STR(again("[9223372036854775808,-9223372036854775809,18446744073709551616]"), "[9.223372036854776e+18, -9.223372036854776e+18, 1.8446744073709552e+19]");
        CHECK_EQ_STR(again("[1e400,-1e400,1e-400,5e-324,1.7976931348623157e308]"), "[Infinity, -Infinity, 0.0, 5e-324, 1.7976931348623157e+308]");
        CHECK_EQ_STR(again("[0.1000000000000000055511151231257827021181583404541015625,0e999999999999]"), "[0.1, 0.0]");
        CHECK_EQ_STR(again("[0.000000000000000000000000000000000000000001,1000000000000000000000.0]"), "[1e-42, 1e+21]");
        static const char *const bad[] = {"-", "01", "-01", "1.", ".5", "1.e5", "1e", "1e+", "+1", "1-2", "1.2.3", "0x10", "--1", "1e5.5", "- 1", "-a"};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(ck_starts(again(bad[i]), "error: "));
    }
    CTEST("the text may end right behind a number") {
        ck_json d = {0};
        CHECK(ck_json_num(ck_json_read(&d, "123456", 3), 0) == 123);
        CHECK(ck_json_num(ck_json_read(&d, "1.2599", 4), 0) == 1.25);
        CHECK(ck_json_num(ck_json_read(&d, "1e3007", 4), 0) == 1e30);
        CHECK(ck_json_read(&d, "truely", 4) && ck_json_read(&d, "\"a\"b", 3) && !ck_json_read(&d, "true", 3) && !ck_json_read(&d, "", 0));
        ck_json_free(&d);
    }
    CTEST("text") {
        ck_json d = {0};
        CHECK_EQ_STR(ck_json_str(read_json(&d, "\"\\\"\\\\\\/\\b\\f\\n\\r\\t|\"")), "\"\\/\b\f\n\r\t|");
        CHECK_EQ_STR(ck_json_str(read_json(&d, "\"\\u0041\\u00e9\\u3042\\uD83D\\uDE00\"")), "A\xC3\xA9\xE3\x81\x82\xF0\x9F\x98\x80");
        CHECK_EQ_STR(ck_json_str(read_json(&d, "\"\\ud83d\\ud83d\\ude00 \\ude00 \\ud83dx \\ud83d\"")),
                     "\xEF\xBF\xBD\xF0\x9F\x98\x80 \xEF\xBF\xBD \xEF\xBF\xBDx \xEF\xBF\xBD");
        const pyj_val *v = read_json(&d, "\"a\\u0000b\"");
        CHECK(v && v->u.sval.len == 3 && memcmp(v->u.sval.ptr, "a\0b", 4) == 0);
        static const char *const bad[] = {"\"", "\"a", "\"\\", "\"\\\"", "\"\\u12\"", "\"\\u12g4\"", "\"\\u123", "\"\\x\"", "\"a\nb\"", "\"\\\n\"", "\"\x1F\"", "'a'"};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) CHECK(!read_json(&d, bad[i]));
        ck_json_free(&d);
    }
    CTEST("every text length, with an escape in every place") {
        ck_json d = {0};
        int wrong = 0;
        for (int n = 0; n < 70; n++)
            for (int at = -1; at < n; at++) {
                char in[100], want[100];
                int o = 0;
                in[o++] = '"';
                for (int i = 0; i < n; i++) {
                    want[i] = i == at ? '\n' : (char)('a' + i % 26);
                    if (i == at) in[o++] = '\\', in[o++] = 'n';
                    else in[o++] = want[i];
                }
                in[o++] = '"', want[n] = 0;
                char *exact = malloc((size_t)o); /* nothing behind it, so a tool can see reading too far */
                memcpy(exact, in, (size_t)o);
                const pyj_val *v = ck_json_read(&d, exact, (size_t)o);
                wrong += !v || v->u.sval.len != (size_t)n || strcmp(v->u.sval.ptr, want);
                wrong += ck_json_read(&d, exact, (size_t)o - 1) != NULL;
                for (int c = 0; at >= 0 && c < 0x20; c++) exact[at + 1] = (char)c, wrong += ck_json_read(&d, exact, (size_t)o) != NULL;
                free(exact);
            }
        CHECK_EQ_INT(wrong, 0);
        ck_json_free(&d);
    }
}

CTEST_SUITE("objects") {
    CTEST("a repeated key keeps its first place and last value") {
        CHECK_EQ_STR(again("{\"a\":1,\"b\":2,\"a\":3}"), "{\"a\": 3, \"b\": 2}");
        CHECK_EQ_STR(again("{\"a\\u0000b\":1,\"a\\u0000c\":2,\"a\":3}"), "{\"a\\u0000b\": 1, \"a\\u0000c\": 2, \"a\": 3}");
        for (int n = 14; n < 80; n++) {
            ck_text t = {0}, want = {0};
            for (int i = 0; i < 2 * n; i++) ck_addf(&t, "%s\"k%d\":%d", i ? "," : "{", i % n, i);
            for (int i = 0; i < n; i++) ck_addf(&want, "%s\"k%d\": %d", i ? ", " : "{", i, n + i);
            ck_addc(&t, '}'), ck_addc(&want, '}');
            CHECK_EQ_STR(again(t.p), want.p);
            ck_text_free(&t), ck_text_free(&want);
        }
    }
    CTEST("200,000 keys") {
        ck_text t = {0};
        ck_json d = {0};
        for (int i = 0; i < 200000; i++) ck_addf(&t, "%s\"key number %d\":%d", i ? "," : "{", i, i);
        ck_addc(&t, '}');
        const pyj_val *v = ck_json_read(&d, t.p, t.len);
        CHECK_EQ_INT(ck_json_len(v), 200000);
        CHECK_EQ_INT(ck_json_int(ck_json_get(v, "key number 199999"), 0), 199999);
        ck_json_free(&d), ck_text_free(&t);
    }
    CTEST("depth") {
        ck_text t = {0};
        for (int n = 511; n <= 514; n++) {
            ck_text_clear(&t);
            for (int i = 0; i < n; i++) ck_add(&t, i & 1 ? "{\"a\":" : "[");
            ck_add(&t, "1");
            for (int i = n - 1; i >= 0; i--) ck_addc(&t, i & 1 ? '}' : ']');
            CHECK(ck_starts(again(t.p), "error: nested too deep") == (n > 512));
        }
        ck_text_clear(&t);
        for (int i = 0; i < 2000; i++) ck_add(&t, i ? ",[[]]" : "[[[]]"); /* side by side is not deep */
        ck_addc(&t, ']');
        CHECK(!ck_starts(again(t.p), "error"));
        ck_text_free(&t);
    }
}

CTEST_SUITE("documents") {
    CTEST("errors say what and where") {
        CHECK_EQ_STR(again("[1 2]"), "error: expected ',' or ']' at line 1, column 4");
        CHECK_EQ_STR(again("{\n  \"a\": 1\n  \"b\": 2\n}"), "error: expected ',' or '}' at line 3, column 3");
        CHECK_EQ_STR(again("[\"\xE3\x81\x82\xE3\x81\x82\", x]"), "error: unexpected character at line 1, column 8");
        CHECK_EQ_STR(again("{\"a\" 1}"), "error: expected ':' at line 1, column 6");
        CHECK_EQ_STR(again("{a: 1}"), "error: expected a key in quotes at line 1, column 2");
        CHECK_EQ_STR(again("[1,]"), "error: unexpected character at line 1, column 4");
        CHECK_EQ_STR(again("{\"a\":1,}"), "error: expected a key in quotes at line 1, column 8");
        CHECK_EQ_STR(again("[1] x"), "error: more text after the end at line 1, column 5");
        CHECK_EQ_STR(again(""), "error: the text ends too early at line 1, column 1");
        CHECK_EQ_STR(again("[\"ab"), "error: this text never ends at line 1, column 2");
        CHECK_EQ_STR(again("\"ab\\q\""), "error: unknown escape at line 1, column 4");
        CHECK_EQ_STR(again("nul"), "error: unexpected character at line 1, column 1");
    }
    CTEST("reading again with the same ck_json") {
        ck_json d = {0};
        for (int i = 0; i < 200; i++) {
            char *s = ck_format("{\"n\":%d,\"s\":\"text %d\"}", i, i), *want = ck_format("text %d", i);
            const pyj_val *v = read_json(&d, s);
            memset(s, '#', strlen(s)); /* the text is not needed any more */
            CHECK_EQ_INT(ck_json_int(ck_json_get(v, "n"), -1), i);
            CHECK_EQ_STR(ck_json_str(ck_json_get(v, "s")), want);
            CHECK(!d.error[0] && !read_json(&d, "[") && d.error[0]);
            free(s), free(want);
        }
        ck_json_free(&d);
        ck_json_free(&d);
    }
    CTEST("an object inside other text") {
        ck_json d = {0};
        const char *s = "Use {braces} like {\"a\":}: ```json\n{\"score\": 7, \"o\": {\"x\": [1]}}\n``` {\"score\": 8}";
        CHECK_EQ_INT(ck_json_int(ck_json_get(ck_json_find(&d, s, strlen(s)), "score"), 0), 7);
        CHECK(!d.error[0]);
        CHECK(!ck_json_find(&d, "no object [1] {", 15));
        CHECK_EQ_STR(d.error, "there is no whole JSON object in the text");
        CHECK(!ck_json_find(&d, "", 0));
        ck_json_free(&d);
    }
    CTEST("files") {
        const char *f = "tests/bin/t_ckjson.json";
        ck_json d = {0};
        CHECK(ck_write_file(f, "[1, 2]\r\n", 8));
        CHECK_EQ_INT(ck_json_len(ck_json_read_file(&d, f)), 2);
        CHECK(ck_remove(f));
        CHECK(!ck_json_read_file(&d, f));
        CHECK_EQ_STR(d.error, "Can't open tests/bin/t_ckjson.json: it isn't there");
        ck_json_free(&d);
    }
    CTEST("a copy outlives the document and can be changed") {
        ck_json d = {0};
        pyj_val *c = ck_json_copy(read_json(&d, "{\"a\":[1,\"x\\u0000y\",null],\"e\":[],\"o\":{},\"f\":1.5,\"b\":true}"));
        ck_json_free(&d);
        pyj_object_set(c, "new", pyj_int(5)), pyj_object_set(c, "f", pyj_str("other"));
        pyj_array_push(c->u.obj.entries[1].val, pyj_int(9)), pyj_array_push(c->u.obj.entries[0].val, pyj_int(8));
        char *t = pyj_dumps(c, -1);
        CHECK_EQ_STR(t, "{\"a\": [1, \"x\\u0000y\", null, 8], \"e\": [9], \"o\": {}, \"f\": \"other\", \"b\": true, \"new\": 5}");
        free(t), pyj_free(c);
        CHECK(ck_json_copy(NULL) == NULL);
    }
    CTEST("looking things up") {
        ck_json d = {0};
        const pyj_val *v = read_json(&d, "{\"i\":3,\"f\":2.9,\"s\":\"t\",\"b\":true,\"z\":null,\"a\":[4,5],\"big\":1e300,\"nan\":NaN}");
        CHECK(ck_json_num(ck_json_get(v, "i"), 0) == 3 && ck_json_num(ck_json_get(v, "f"), 0) == 2.9);
        CHECK(ck_json_num(ck_json_get(v, "s"), -1) == -1 && ck_json_num(ck_json_get(v, "none"), -1) == -1);
        CHECK(ck_json_int(ck_json_get(v, "f"), 0) == 2 && ck_json_int(ck_json_get(v, "big"), -1) == -1 && ck_json_int(ck_json_get(v, "nan"), -1) == -1);
        CHECK_EQ_STR(ck_json_str(ck_json_get(v, "s")), "t");
        CHECK(!ck_json_str(ck_json_get(v, "i")) && !ck_json_str(NULL));
        CHECK(ck_json_bool(ck_json_get(v, "b"), false) && ck_json_bool(ck_json_get(v, "i"), true) && !ck_json_bool(NULL, false));
        CHECK(ck_json_is_null(ck_json_get(v, "z")) && ck_json_is_null(NULL) && !ck_json_is_null(v));
        const pyj_val *a = ck_json_get(v, "a");
        CHECK(ck_json_len(v) == 8 && ck_json_len(a) == 2 && ck_json_len(ck_json_get(v, "i")) == 0 && ck_json_len(NULL) == 0);
        CHECK(ck_json_int(ck_json_at(a, 1), 0) == 5 && !ck_json_at(a, 2) && ck_json_at(v, 5) == a && !ck_json_at(NULL, 0));
        CHECK_EQ_STR(ck_json_key(v, 1), "f");
        CHECK(!ck_json_key(v, 8) && !ck_json_key(a, 0) && !ck_json_get(a, "i"));
        ck_json_free(&d);
    }
}

CTEST_MAIN()
