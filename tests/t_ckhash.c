#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckhash.h"
#include "ckparallel.h"
#include "ckpath.h"

#define DIR_NAME "tests/bin/hash_tmp"

static const char *hex1(const void *d, size_t n) {
    static char t[41];
    uint8_t s[CK_SHA1];
    ck_sha1(d, n, s), ck_hex(s, sizeof s, t);
    return t;
}
static const char *hex256(const void *d, size_t n) {
    static char t[65];
    uint8_t s[CK_SHA256];
    ck_sha256(d, n, s), ck_hex(s, sizeof s, t);
    return t;
}
static void many(void *ctx, size_t i) {
    int *wrong = ctx;
    for (int k = 0; k < 300; k++) {
        uint8_t a[CK_SHA1], b[CK_SHA256];
        char t[65];
        ck_sha1("abc", 3, a), ck_hex(a, sizeof a, t);
        if (strcmp(t, "a9993e364706816aba3e25717850c26c9cd0d89d")) wrong[i]++;
        ck_sha256("abc", 3, b), ck_hex(b, sizeof b, t);
        if (strcmp(t, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad")) wrong[i]++;
    }
}

CTEST_SUITE("fingerprints") {
    CTEST("the published answers") {
        CHECK_EQ_STR(hex1("", 0), "da39a3ee5e6b4b0d3255bfef95601890afd80709");
        CHECK_EQ_STR(hex1("abc", 3), "a9993e364706816aba3e25717850c26c9cd0d89d");
        CHECK_EQ_STR(hex1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56), "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
        CHECK_EQ_STR(hex256("", 0), "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
        CHECK_EQ_STR(hex256("abc", 3), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
        CHECK_EQ_STR(hex256("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 56), "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
        char *a = ck_alloc(1000000);
        memset(a, 'a', 1000000);
        CHECK_EQ_STR(hex1(a, 1000000), "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
        CHECK_EQ_STR(hex256(a, 1000000), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
        free(a);
    }
    CTEST("in pieces, it is the same") {
        static const char text[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";
        for (int kind = CK_SHA1; kind <= CK_SHA256; kind += CK_SHA256 - CK_SHA1) {
            uint8_t whole[CK_SHA256], parts[CK_SHA256];
            if (kind == CK_SHA1) ck_sha1(text, 56, whole);
            else ck_sha256(text, 56, whole);
            for (size_t step = 1; step <= 56; step += 5) {
                ck_hash *h = ck_hash_begin(kind);
                ck_hash_add(h, text, 0);
                for (size_t at = 0; at < 56; at += step) ck_hash_add(h, text + at, at + step > 56 ? 56 - at : step);
                ck_hash_end(h, parts);
                CHECK(!memcmp(whole, parts, (size_t)kind));
            }
        }
        ck_hash_end(ck_hash_begin(CK_SHA256), NULL); /* given up: nothing is left behind */
        ck_hash_end(NULL, NULL);
    }
    CTEST("a file, also a large and an empty one") {
        ck_make_dirs(DIR_NAME);
        const char *big = DIR_NAME "/\xE3\x81\x82 big.bin", *none = DIR_NAME "/empty.bin";
        size_t n = (3u << 20) + 17;
        uint8_t *data = ck_alloc(n), a[CK_SHA256], b[CK_SHA256];
        for (size_t i = 0; i < n; i++) data[i] = (uint8_t)(i * 31 + i / 251);
        CHECK(ck_write_file(big, data, n) && ck_write_file(none, "", 0));
        ck_sha256(data, n, a);
        CHECK(ck_hash_file(CK_SHA256, big, b) && !memcmp(a, b, CK_SHA256));
        ck_sha1(data, n, a);
        CHECK(ck_hash_file(CK_SHA1, big, b) && !memcmp(a, b, CK_SHA1));
        ck_sha1("", 0, a);
        CHECK(ck_hash_file(CK_SHA1, none, b) && !memcmp(a, b, CK_SHA1));
        memset(b, 7, sizeof b);
        CHECK(!ck_hash_file(CK_SHA1, DIR_NAME "/missing.bin", b) && ck_missing() && b[0] == 7);
        free(data), ck_remove(big), ck_remove(none);
    }
    CTEST("from many threads at once") {
        int wrong[16] = {0}, sum = 0;
        ck_each(16, 16, many, wrong);
        for (int i = 0; i < 16; i++) sum += wrong[i];
        CHECK_EQ_INT(sum, 0);
    }
}

CTEST_SUITE("bytes as text") {
    CTEST("hex") {
        char t[9];
        ck_hex("\x00\x0f\xa5\xff", 4, t);
        CHECK_EQ_STR(t, "000fa5ff");
        ck_hex("", 0, t);
        CHECK_EQ_STR(t, "");
    }
    CTEST("Base64, both kinds, and back") {
        static const char *const in[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
        static const char *const out[] = {"", "Zg==", "Zm8=", "Zm9v", "Zm9vYg==", "Zm9vYmE=", "Zm9vYmFy"};
        static const char *const url[] = {"", "Zg", "Zm8", "Zm9v", "Zm9vYg", "Zm9vYmE", "Zm9vYmFy"};
        for (int i = 0; i < 7; i++) {
            char *a = ck_base64(in[i], strlen(in[i]), false), *b = ck_base64(in[i], strlen(in[i]), true);
            CHECK_EQ_STR(a, out[i]);
            CHECK_EQ_STR(b, url[i]);
            size_t n = 99;
            char *back = ck_base64_read(a, &n);
            CHECK(back && n == strlen(in[i]) && !strcmp(back, in[i]));
            free(back), back = ck_base64_read(b, &n);
            CHECK(back && n == strlen(in[i]) && !strcmp(back, in[i]));
            free(back), free(a), free(b);
        }
        char *a = ck_base64("\xfb\xff\xbe", 3, false), *b = ck_base64("\xfb\xff\xbe", 3, true);
        CHECK(!strcmp(a, "+/++") && !strcmp(b, "-_--"));
        free(a), free(b);
        uint8_t all[256];
        for (int i = 0; i < 256; i++) all[i] = (uint8_t)i;
        for (size_t n = 0; n <= 256; n += 7) {
            size_t got = 0;
            char *t = ck_base64(all, n, n & 1);
            uint8_t *back = ck_base64_read(t, &got);
            CHECK(back && got == n && !memcmp(back, all, n));
            free(t), free(back);
        }
    }
    CTEST("what is not Base64 is refused") {
        static const char *const bad[] = {"Z", "Zg=", "Zg===", "Zm9v=", "Z g=", "Zm9*", "=", "Zh==", "Zm9=", "Zg==Zg=="};
        size_t n = 77;
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++)
            if (ck_base64_read(bad[i], &n) || n != 77) { printf("  took \"%s\"\n", bad[i]); CHECK(false); }
        CHECK_EQ_STR(ck_error(), "\"Zg==Zg==\" is not Base64");
        void *p = ck_base64_read("", NULL);
        CHECK(p != NULL);
        free(p);
    }
}

CTEST_SUITE("secrets") {
    CTEST("random bytes differ, and fill all they are given") {
        uint8_t a[64] = {0}, b[64] = {0}, seen = 0;
        ck_secret_bytes(a, sizeof a), ck_secret_bytes(b, sizeof b);
        CHECK(memcmp(a, b, sizeof a) != 0);
        int zero = 0;
        for (int round = 0; round < 8; round++) { /* a byte that is never written would stay 0 in every round */
            ck_secret_bytes(a, sizeof a);
            for (size_t i = 0; i < sizeof a; i++) b[i] |= a[i];
        }
        for (size_t i = 0; i < sizeof b; i++) zero += !b[i], seen |= b[i];
        CHECK(zero == 0 && seen == 255);
        ck_secret_bytes(a, 0);
    }
    CTEST("random text is safe in a web address") {
        char *a = ck_secret_text(43), *b = ck_secret_text(43), *none = ck_secret_text(0);
        CHECK(strlen(a) == 43 && strlen(b) == 43 && strcmp(a, b) != 0 && !none[0]);
        CHECK(strspn(a, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_") == 43);
        int kinds[64] = {0}, used = 0;
        char *lots = ck_secret_text(6400);
        for (int i = 0; i < 6400; i++) kinds[strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_", lots[i]) - "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_"]++;
        for (int i = 0; i < 64; i++) used += kinds[i] > 40 && kinds[i] < 180; /* about 100 of each */
        CHECK_EQ_INT(used, 64);
        free(a), free(b), free(none), free(lots);
    }
}

CTEST_MAIN()
