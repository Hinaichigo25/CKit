#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "ctest.h"
#include "ckpack.h"
#include "ckpath.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>

#include <psapi.h>
#endif

/* The packed files in tests/fixtures/unpack were made by Python's zlib, gzip and zipfile (which are zlib itself),
   so this reads what a real packer writes. text.raw and mixed.raw are what went in. */
#define FIX "tests/fixtures/unpack/"
#define TMP "tests/bin/unpack_tmp"

static char *text, *mixed;
static size_t text_len, mixed_len;

static bool same(const char *file, const void *want, size_t want_len, void *(*unpack)(const void *, size_t, size_t, size_t *)) {
    size_t n, got = 99;
    char *packed = ck_read_file(file, &n);
    if (!packed) return false;
    char *out = unpack(packed, n, 0, &got);
    bool ok = out && got == want_len && !memcmp(out, want, got) && out[got] == 0;
    if (!ok) printf("  %s: %s\n", file, out ? "differs" : ck_error());
    free(out), free(packed);
    return ok;
}
#define FAILS(call, words)               \
    do {                                 \
        CHECK(!(call));                  \
        CHECK_EQ_STR(ck_error(), words); \
    } while (0)
#define DAMAGED "The packed data is damaged or cut off"

CTEST_SUITE("unpack") {
    CTEST("zlib: every kind of block, every level") {
        CHECK(text && mixed && text_len == 60000 && mixed_len == 103240);
        CHECK(same(FIX "text.1.z", text, text_len, ck_unpack_zlib));
        CHECK(same(FIX "text.6.z", text, text_len, ck_unpack_zlib));
        CHECK(same(FIX "text.9.z", text, text_len, ck_unpack_zlib));
        CHECK(same(FIX "text.fixed.z", text, text_len, ck_unpack_zlib));     /* the built-in codes */
        CHECK(same(FIX "text.window512.z", text, text_len, ck_unpack_zlib)); /* a small window */
        CHECK(same(FIX "mixed.0.z", mixed, mixed_len, ck_unpack_zlib));      /* stored blocks */
        CHECK(same(FIX "mixed.1.z", mixed, mixed_len, ck_unpack_zlib));
        CHECK(same(FIX "mixed.9.z", mixed, mixed_len, ck_unpack_zlib));
        CHECK(same(FIX "mixed.huff.z", mixed, mixed_len, ck_unpack_zlib));    /* codes only, nothing repeated */
        CHECK(same(FIX "mixed.flushes.z", mixed, mixed_len, ck_unpack_zlib)); /* hundreds of small blocks */
        CHECK(same(FIX "empty.z", "", 0, ck_unpack_zlib));
        CHECK(same(FIX "text.deflate", text, text_len, ck_unpack_raw));
        CHECK(same(FIX "text.9.z", text, text_len, ck_unpack)); /* which finds out what it is */
    }
    CTEST("gzip: with all its optional fields, and several in a row") {
        CHECK(same(FIX "text.gz", text, text_len, ck_unpack_gzip));
        CHECK(same(FIX "mixed.fields.gz", mixed, mixed_len, ck_unpack_gzip));
        CHECK(same(FIX "two.gz", text, 3000, ck_unpack_gzip)); /* two members, then padding */
        CHECK(same(FIX "text.gz", text, text_len, ck_unpack));
        size_t n = 1;
        char *out = ck_unpack_file(FIX "text.gz", 0, &n);
        CHECK(out && n == text_len && !memcmp(out, text, n));
        free(out);
        CHECK(!ck_unpack_file(FIX "text.raw", 0, &n) && n == 0);
        CHECK_EQ_STR(ck_error(), "Can't unpack " FIX "text.raw: " DAMAGED);
        CHECK(!ck_unpack_file(FIX "no such file", 0, &n) && strstr(ck_error(), "no such file"));
    }
    CTEST("a limit on what may come out, to the byte") {
        size_t n, got;
        char *packed = ck_read_file(FIX "mixed.9.z", &n), *out;
        CHECK((out = ck_unpack_zlib(packed, n, mixed_len, &got)) && got == mixed_len);
        free(out);
        CHECK((out = ck_unpack_zlib(packed, n, mixed_len + 1, NULL)) != NULL);
        free(out);
        FAILS(ck_unpack_zlib(packed, n, mixed_len - 1, &got), "The packed data unpacks to more than the 103239 bytes that are allowed");
        CHECK(got == 0);
        FAILS(ck_unpack_zlib(packed, n, 1, &got), "The packed data unpacks to more than the 1 bytes that are allowed");
        FAILS(ck_unpack_zlib(packed, n, 5000, &got), "The packed data unpacks to more than the 5000 bytes that are allowed");
        free(packed);
        packed = ck_read_file(FIX "mixed.0.z", &n); /* the same for stored blocks */
        CHECK((out = ck_unpack_zlib(packed, n, mixed_len, &got)) && got == mixed_len);
        free(out);
        CHECK(!ck_unpack_zlib(packed, n, mixed_len - 1, &got) && strstr(ck_error(), "more than"));
        free(packed);
        packed = ck_read_file(FIX "text.gz", &n);
        CHECK(!ck_unpack(packed, n, 100, &got) && strstr(ck_error(), "more than the 100 bytes"));
        free(packed);
    }
    CTEST("damaged data is refused, wherever the damage is, and never read past its end") {
        size_t n, got;
        FAILS(ck_unpack_zlib("", 0, 0, &got), DAMAGED);
        FAILS(ck_unpack_gzip("", 0, 0, &got), DAMAGED);
        FAILS(ck_unpack("x", 1, 0, &got), DAMAGED);
        FAILS(ck_unpack_raw("", 0, 0, &got), DAMAGED);
        FAILS(ck_unpack_zlib("this is not packed at all", 25, 0, &got), DAMAGED);
        const char *files[] = {FIX "text.6.z", FIX "mixed.flushes.z", FIX "mixed.fields.gz", FIX "mixed.0.z", FIX "text.fixed.z"};
        for (size_t f = 0; f < 5; f++) {
            char *packed = ck_read_file(files[f], &n);
            CHECK(packed != NULL);
            if (!packed) continue;
            /* cut off anywhere: a copy of exactly that length, so that reading past it would be reading past the memory */
            int passed = 0;
            for (size_t cut = 0; cut < n; cut += cut < 600 || n - cut < 600 ? 1 : 97) {
                char *part = malloc(cut ? cut : 1);
                memcpy(part, packed, cut);
                char *out = ck_unpack(part, cut, 0, &got);
                passed += out != NULL;
                free(out), free(part);
            }
            CHECK_EQ_INT(passed, 0);
            /* one bit changed: the checksum catches what still unpacks. (A few bits mean nothing: gzip's header has some,
               and so has the padding before a stored block. Changing those must change nothing.) */
            const char *want = f == 0 || f == 4 ? text : mixed;
            size_t want_len = f == 0 || f == 4 ? text_len : mixed_len;
            uint32_t seed = 12345 + (uint32_t)f;
            int slipped = 0;
            for (int t = 0; t < 400; t++) {
                seed = seed * 1664525u + 1013904223u;
                size_t at = (seed >> 8) % n;
                if (f == 2 && at < 40) continue;
                packed[at] ^= (char)(1 << (seed >> 29));
                char *out = ck_unpack(packed, n, 0, &got);
                slipped += out && (got != want_len || memcmp(out, want, got));
                free(out);
                packed[at] ^= (char)(1 << (seed >> 29));
            }
            CHECK_EQ_INT(slipped, 0);
            /* noise from here to the end */
            for (int t = 0; t < 200; t++) {
                seed = seed * 1664525u + 1013904223u;
                size_t at = 2 + (seed >> 8) % (n - 2), len = n - at < 64 ? n - at : 64;
                char keep[64];
                memcpy(keep, packed + at, len);
                for (size_t i = 0; i < len; i++) seed = seed * 1664525u + 1013904223u, packed[at + i] = (char)(seed >> 24);
                free(ck_unpack(packed, n, 1 << 22, &got));
                memcpy(packed + at, keep, len);
            }
            free(packed);
        }
    }
    CTEST("the checksums") {
        CHECK(ck_crc32(0, "", 0) == 0 && ck_adler32(1, "", 0) == 1);
        CHECK(ck_crc32(0, "123456789", 9) == 0xCBF43926u);
        CHECK(ck_adler32(1, "Wikipedia", 9) == 0x11E60398u);
        uint32_t whole = ck_crc32(0, mixed, mixed_len), a = ck_adler32(1, mixed, mixed_len);
        for (size_t cut = 0; cut < 40; cut++) { /* in two parts, cut at every kind of place */
            CHECK(ck_crc32(ck_crc32(0, mixed, cut * 2551), mixed + cut * 2551, mixed_len - cut * 2551) == whole);
            CHECK(ck_adler32(ck_adler32(1, mixed, cut * 2551), mixed + cut * 2551, mixed_len - cut * 2551) == a);
        }
    }
    CTEST("a zip file: what is inside, and reading it") {
        ck_zip *z = ck_zip_open(FIX "plain.zip");
        CHECK(z != NULL);
        if (!z) return;
        CHECK_EQ_INT((int)ck_zip_count(z), 6);
        const ck_zip_entry *e = ck_zip_at(z, 0);
        CHECK_EQ_STR(e->name, "readme.txt");
        CHECK(e->size == 60000 && e->packed > 0 && e->packed < 30000 && !e->folder && e->safe);
        CHECK(e->changed == ck_from_local((ck_when){2024, 2, 29, 13, 45, 58}));
        e = ck_zip_at(z, 1);
        CHECK(!strcmp(e->name, "docs/") && e->folder && e->size == 0 && e->safe);
        CHECK_EQ_STR(ck_zip_at(z, 5)->name, "caf\xc3\xa9 \xe6\x97\xa5\xe6\x9c\xac.txt");
        CHECK(!ck_zip_at(z, 6));
        size_t at = 99, n = 99;
        CHECK(ck_zip_find(z, "docs/stored.bin", &at) && at == 2);
        CHECK(ck_zip_find(z, "docs\\deep\\mixed.bin", &at) && at == 3);
        CHECK(ck_zip_find(z, "README.TXT", &at) && at == 0 && ck_zip_find(z, "readme.txt", NULL));
        CHECK(!ck_zip_find(z, "nothing.txt", &at) && at == 0 && !ck_zip_find(z, "", &at));
        char *d = ck_zip_read(z, 0, 0, &n);
        CHECK(d && n == text_len && !memcmp(d, text, n) && d[n] == 0);
        free(d);
        d = ck_zip_read(z, 3, mixed_len, &n);
        CHECK(d && n == mixed_len && !memcmp(d, mixed, n));
        free(d);
        d = ck_zip_read(z, 2, 0, &n); /* stored as it is */
        CHECK(d && n == 20000 && !memcmp(d, mixed + 20000, n) && d[n] == 0);
        free(d);
        d = ck_zip_read(z, 4, 0, &n);
        CHECK(d && n == 0 && !*d);
        free(d);
        d = ck_zip_read(z, 5, 0, &n);
        CHECK(d && !strcmp(d, "h\xc3\xa9llo"));
        free(d);
        d = ck_zip_read(z, 0, 0, &n); /* again, and out of order */
        CHECK(d && n == text_len);
        free(d);
        CHECK(!ck_zip_read(z, 3, 1000, &n) && n == 0);
        CHECK_EQ_STR(ck_error(), "docs/deep/mixed.bin in " FIX "plain.zip unpacks to more than the 1000 bytes that are allowed");
        FAILS(ck_zip_read(z, 6, 0, &n), FIX "plain.zip has no entry 6");
        ck_zip_close(z);
        ck_zip_close(NULL);
    }
    CTEST("zips of other makes: from memory, large-file records, glued behind a program, old DOS names") {
        size_t len, n, at;
        char *data = ck_read_file(FIX "zip64.zip", &len), *d;
        ck_zip *z = ck_zip_open_mem(data, len);
        CHECK(z && ck_zip_count(z) == 2 && ck_zip_at(z, 0)->size == 60000);
        if (z) {
            CHECK((d = ck_zip_read(z, 0, 0, &n)) && n == text_len && !memcmp(d, text, n));
            free(d);
            CHECK((d = ck_zip_read(z, 1, 0, &n)) && !strcmp(d, "second"));
            free(d);
        }
        ck_zip_close(z), free(data);
        const char *whole[] = {FIX "zip64end.zip", FIX "glued.zip"};
        for (int i = 0; i < 2; i++) {
            z = ck_zip_open(whole[i]);
            CHECK(z && ck_zip_count(z) == 6 && ck_zip_find(z, "docs/deep/mixed.bin", &at));
            if (!z) continue;
            CHECK((d = ck_zip_read(z, at, 0, &n)) && n == mixed_len && !memcmp(d, mixed, n));
            free(d);
            ck_zip_close(z);
        }
        z = ck_zip_open(FIX "dos.zip");
        CHECK(z && ck_zip_count(z) == 1);
        if (z) CHECK_EQ_STR(ck_zip_at(z, 0)->name, "gr\xc3\xbc\xc3\x9f" "e \xc2\xa2" "ber/a.txt"); /* "grüße ¢ber/a.txt", and the \ a / */
        ck_zip_close(z);
    }
    CTEST("what is no zip, or a damaged one, says so") {
        size_t n;
        CHECK(!ck_zip_open(FIX "text.raw"));
        CHECK_EQ_STR(ck_error(), FIX "text.raw is not a zip file that can be read: it has no list of what is inside");
        CHECK(!ck_zip_open(FIX "cut.zip") && strstr(ck_error(), "not a zip file"));
        CHECK(!ck_zip_open(FIX "no such.zip") && strstr(ck_error(), "no such.zip"));
        FAILS(ck_zip_open_mem("", 0), "The zip data is not a zip file that can be read: it has no list of what is inside");
        FAILS(ck_zip_open_mem("PK\5\6\0\0\0\0\7\0\7\0\0\0\1\0\0\0\0\0\0\0", 22), "The zip data is not a zip file that can be read: its list of what is inside is damaged");
        FAILS(ck_zip_open_mem("PK\5\6\1\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 22), "The zip data is not a zip file that can be read: it is one part of a zip split over several files");
        ck_zip *z = ck_zip_open_mem("PK\5\6\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0\0", 22); /* an empty one is a zip */
        CHECK(z && ck_zip_count(z) == 0 && ck_zip_unpack(z, TMP "/nothing", 0));
        ck_zip_close(z);

        z = ck_zip_open(FIX "locked.zip");
        CHECK(z != NULL);
        if (z) {
            FAILS(ck_zip_read(z, 0, 0, &n), "a.txt in " FIX "locked.zip needs a password");
            char *d = ck_zip_read(z, 1, 0, &n); /* the other entry is fine */
            CHECK(d && !strcmp(d, "fine"));
            free(d);
            FAILS(ck_zip_unpack(z, TMP "/locked", 0), FIX "locked.zip needs a password");
            CHECK(!ck_is_dir(TMP "/locked"));
        }
        ck_zip_close(z);
        z = ck_zip_open(FIX "method.zip");
        if (z) FAILS(ck_zip_read(z, 0, 0, &n), "a.txt in " FIX "method.zip is packed in a way that is not supported (method 14)");
        ck_zip_close(z);
        const char *broken[] = {FIX "flipped.zip", FIX "wrongsum.zip"};
        for (int i = 0; i < 2; i++) {
            z = ck_zip_open(broken[i]);
            CHECK(z != NULL);
            if (!z) continue;
            CHECK(!ck_zip_read(z, 0, 0, &n) && ck_starts(ck_error(), "a.txt in ") && ck_ends(ck_error(), " is damaged"));
            ck_zip_close(z);
        }
        /* any byte of the list changed: never a crash, never a read outside */
        size_t len;
        char *data = ck_read_file(FIX "plain.zip", &len);
        uint32_t seed = 99;
        for (int t = 0; data && t < 3000; t++) {
            seed = seed * 1664525u + 1013904223u;
            size_t at = len - 1 - (seed >> 8) % 500;
            char was = data[at];
            data[at] = (char)(seed >> 24);
            char *copy = malloc(len);
            memcpy(copy, data, len);
            z = ck_zip_open_mem(copy, len);
            for (size_t i = 0; z && i < ck_zip_count(z); i++) free(ck_zip_read(z, i, 1 << 20, &n));
            ck_zip_close(z), free(copy);
            data[at] = was;
        }
        free(data);
    }
    CTEST("unpacking into a folder, and names that would leave it") {
        ck_remove_tree(TMP);
        ck_zip *z = ck_zip_open(FIX "plain.zip");
        CHECK(z && ck_zip_unpack(z, TMP "/out/deeper", 0));
        size_t n;
        char *d = ck_read_file(TMP "/out/deeper/docs/deep/mixed.bin", &n);
        CHECK(d && n == mixed_len && !memcmp(d, mixed, n));
        free(d);
        CHECK(ck_file_size(TMP "/out/deeper/readme.txt") == 60000 && ck_file_size(TMP "/out/deeper/docs/empty.txt") == 0 && ck_is_dir(TMP "/out/deeper/docs"));
        CHECK(ck_file_size(TMP "/out/deeper/caf\xc3\xa9 \xe6\x97\xa5\xe6\x9c\xac.txt") == 6);
        CHECK(ck_zip_unpack(z, TMP "/out/deeper", 0)); /* again, over what is there */
        FAILS(ck_zip_unpack(z, TMP "/small", 100000), FIX "plain.zip unpacks to more than the 100000 bytes that are allowed");
        CHECK(!ck_is_dir(TMP "/small"));
        CHECK(z && ck_zip_save(z, 0, TMP "/single/a/b/readme copy.txt") && ck_file_size(TMP "/single/a/b/readme copy.txt") == 60000);
        CHECK(z && ck_zip_save(z, 1, TMP "/single/made") && ck_is_dir(TMP "/single/made"));
        CHECK(z && !ck_zip_save(z, 77, TMP "/single/x"));
        ck_zip_close(z);

        z = ck_zip_open(FIX "unsafe.zip");
        CHECK(z && ck_zip_count(z) == 11);
        if (z) {
            CHECK(ck_zip_at(z, 0)->safe);
            int unsafe = 0;
            for (size_t i = 1; i < ck_zip_count(z); i++) unsafe += !ck_zip_at(z, i)->safe;
            CHECK_EQ_INT(unsafe, 10);
            CHECK_EQ_STR(ck_zip_at(z, 8)->name, "../../evil2.txt");
            FAILS(ck_zip_unpack(z, TMP "/unsafe/a/b", 0), FIX "unsafe.zip holds \"../../evil.txt\", a name that would not stay inside the folder");
            CHECK(!ck_is_dir(TMP "/unsafe") && !ck_is_file(TMP "/evil.txt"));
            char *d2 = ck_zip_read(z, 1, 0, &n); /* reading it is no danger: where it goes is the caller's choice */
            CHECK(d2 && !strcmp(d2, "evil"));
            free(d2);
        }
        ck_zip_close(z);
        ck_remove_tree(TMP);
    }
    CTEST("how fast") {
        size_t n, got;
        char *packed = ck_read_file(FIX "text.6.z", &n);
        double best = 1e9;
        for (int r = 0; r < 30; r++) {
            double t0 = ck_seconds();
            for (int k = 0; k < 20; k++) free(ck_unpack_zlib(packed, n, 0, &got));
            double t = (ck_seconds() - t0) / 20;
            if (t < best) best = t;
        }
        printf("  text: %.0f MB a second\n", (double)text_len / best / 1e6);
        free(packed);
        double t0 = ck_seconds();
        uint32_t c = 0;
        for (int k = 0; k < 200; k++) c = ck_crc32(c, mixed, mixed_len);
        printf("  crc32: %.0f MB a second\n", 200.0 * (double)mixed_len / (ck_seconds() - t0) / 1e6);
        CHECK(c != 0);
    }
}

/* ---- packing ---- */
static uint32_t rnd_state = 12345;
static uint32_t rnd(void) { return rnd_state = rnd_state * 1664525u + 1013904223u; }
/* Packs in all three wrappings and at every level, unpacks, and compares. Gives the zlib size at CK_PACK_NORMAL. */
static size_t there_and_back(const char *what, const void *data, size_t len) {
    static void *(*const pack[])(const void *, size_t, ck_pack_level, size_t *) = {ck_pack_raw, ck_pack_zlib, ck_pack_gzip};
    static void *(*const unpack[])(const void *, size_t, size_t, size_t *) = {ck_unpack_raw, ck_unpack_zlib, ck_unpack_gzip};
    size_t normal = 0;
    for (int w = 0; w < 3; w++)
        for (int level = CK_PACK_NORMAL; level <= CK_PACK_NONE; level++) {
            size_t n = 0, got = 99;
            uint8_t *small = pack[w](data, len, (ck_pack_level)level, &n);
            char *back = unpack[w](small, n, len + 1, &got);
            bool ok = back && got == len && (!len || !memcmp(back, data, len)) && n <= len + len / 30000 * 5 + 64;
            if (!ok) printf("  %s, wrapping %d, level %d: %s (%zu -> %zu)\n", what, w, level, back ? "differs or too large" : ck_error(), len, n);
            CHECK(ok);
            if (w == 1 && level == CK_PACK_NORMAL) normal = n;
            free(back), free(small);
        }
    return normal;
}
static int64_t entry_at(ck_zip *z, const char *name) {
    size_t at;
    return ck_zip_find(z, name, &at) ? (int64_t)at : -1;
}

CTEST_SUITE("pack") {
    CTEST("what is packed unpacks to the same, whatever it is") {
        CHECK(there_and_back("nothing", NULL, 0) <= 16);
        CHECK(there_and_back("one byte", "a", 1) <= 16);
        CHECK(there_and_back("three", "abc", 3) <= 16);
        size_t t = there_and_back("text", text, text_len), m = there_and_back("mixed", mixed, mixed_len);
        int64_t z6 = ck_file_size(FIX "text.6.z"), z9 = ck_file_size(FIX "mixed.9.z");
        printf("  text: %zu bytes, zlib's own %lld; mixed: %zu, zlib at its best %lld\n", t, (long long)z6, m, (long long)z9);
        CHECK(z6 > 0 && (int64_t)t <= z6 + z6 / 50); /* within 2% of zlib at the same setting */
        CHECK(z9 > 0 && (int64_t)m <= z9 + z9 / 20);

        size_t big = 3 << 20;
        uint8_t *b = ck_alloc(big);
        memset(b, 'x', big);
        CHECK(there_and_back("the same byte", b, big) < 4000); /* a thousand to one */
        for (size_t i = 0; i < big; i++) b[i] = (uint8_t)(rnd() >> 24);
        CHECK(there_and_back("noise", b, big) <= big + big / 5000); /* grows by next to nothing */
        for (size_t i = 0; i < big; i++) b[i] = (uint8_t)("ACGT"[rnd() >> 30]);
        CHECK(there_and_back("four letters", b, big) < big / 3);
        for (size_t i = 0; i < big; i++) b[i] = (uint8_t)(i % 40000 < 20000 ? i * 7 : rnd() >> 24); /* copies from 32768 back and further */
        there_and_back("far copies", b, big);
        for (size_t i = 0; i < big; i++) b[i] = (uint8_t)(i < 70000 ? rnd() >> 24 : b[i - 32768]); /* exactly as far as a copy can reach */
        CHECK(there_and_back("the far edge", b, big) < 110000); /* 70,000 of noise, the rest copies */
        for (size_t n = 0; n < 600; n++) { /* every short length, where the ends are */
            size_t got = 0, len = 0;
            uint8_t *small = ck_pack_zlib(text + n, n, CK_PACK_NORMAL, &len);
            char *back = ck_unpack_zlib(small, len, 0, &got);
            if (!back || got != n || memcmp(back, text + n, n)) CHECK(n == (size_t)-1);
            free(back), free(small);
        }
        free(b);
    }
    CTEST("a .gz file is the same every time, and other programs' kind") {
        ck_remove_tree(TMP);
        CHECK(ck_make_dirs(TMP) && ck_write_file(TMP "/in.txt", text, text_len));
        CHECK(ck_pack_file(TMP "/in.txt", TMP "/a.gz", CK_PACK_NORMAL) && ck_pack_file(TMP "/in.txt", TMP "/b.gz", CK_PACK_NORMAL));
        size_t na, nb, got;
        char *a = ck_read_file(TMP "/a.gz", &na), *b = ck_read_file(TMP "/b.gz", &nb);
        CHECK(a && b && na == nb && !memcmp(a, b, na) && (uint8_t)a[0] == 0x1f && (uint8_t)a[1] == 0x8b && a[2] == 8);
        char *back = ck_unpack_file(TMP "/a.gz", 0, &got);
        CHECK(back && got == text_len && !memcmp(back, text, got));
        CHECK(!ck_is_file(TMP "/a.gz.tmp"));
        CHECK(!ck_pack_file(TMP "/none.txt", TMP "/c.gz", CK_PACK_NORMAL) && ck_missing() && !ck_is_file(TMP "/c.gz"));
        free(a), free(b), free(back);
    }
    CTEST("a zip is written and read back: names, times, folders") {
        ck_zip_new *out = ck_zip_begin(TMP "/out.zip");
        int64_t when = ck_from_utc((ck_when){2024, 2, 29, 13, 37, 41}); /* an odd second: the old place for times can't hold it */
        CHECK(ck_zip_add(out, "readme.txt", text, text_len, when));
        CHECK(ck_zip_add(out, "docs\\caf\xc3\xa9 \xe6\x97\xa5.txt", "hello", 5, 0)); /* \ becomes / */
        CHECK(ck_zip_add(out, "empty.bin", NULL, 0, when));
        uint8_t noise[5000];
        for (size_t i = 0; i < sizeof noise; i++) noise[i] = (uint8_t)(rnd() >> 24);
        CHECK(ck_zip_add(out, "noise.bin", noise, sizeof noise, when));
        ck_zip_level(out, CK_PACK_NONE);
        CHECK(ck_zip_add(out, "as it is.txt", text, text_len, when));
        CHECK(ck_zip_added(out) == 5 && !ck_is_file(TMP "/out.zip")); /* not there before the end */
        CHECK(ck_zip_end(out) && ck_is_file(TMP "/out.zip") && !ck_is_file(TMP "/out.zip.tmp"));

        ck_zip *z = ck_zip_open(TMP "/out.zip");
        CHECK(z && ck_zip_count(z) == 5);
        if (z) {
            const ck_zip_entry *e = ck_zip_at(z, 0);
            CHECK(!strcmp(e->name, "readme.txt") && e->size == (int64_t)text_len && e->packed < e->size / 2 && e->changed == when && e->safe);
            CHECK(entry_at(z, "docs/caf\xc3\xa9 \xe6\x97\xa5.txt") == 1);
            CHECK(ck_zip_at(z, 3)->packed == 5000 && ck_zip_at(z, 4)->packed == (int64_t)text_len); /* kept as they are */
            size_t n = 9;
            char *got = ck_zip_read(z, 0, 0, &n);
            CHECK(got && n == text_len && !memcmp(got, text, n));
            free(got);
            got = ck_zip_read(z, 2, 0, &n);
            CHECK(got && n == 0);
            free(got);
            got = ck_zip_read(z, 3, 0, &n);
            CHECK(got && n == 5000 && !memcmp(got, noise, n));
            free(got);
            int64_t now = ck_now();
            CHECK(ck_zip_at(z, 1)->changed >= now - 60 && ck_zip_at(z, 1)->changed <= now);
            ck_zip_close(z);
        }
    }
    CTEST("what must not go into a zip is refused, and then there is no file") {
        ck_zip_new *out = ck_zip_begin(TMP "/bad.zip");
        CHECK(ck_zip_add(out, "a.txt", "1", 1, 0));
        CHECK(!ck_zip_add(out, "A.TXT", "2", 1, 0));
        CHECK_EQ_STR(ck_error(), "Can't add \"A.TXT\" to " TMP "/bad.zip: that name is in it already");
        CHECK(!ck_zip_add(out, "b.txt", "3", 1, 0)); /* after a failure nothing more is taken */
        CHECK(!ck_zip_end(out) && strstr(ck_error(), "that name is in it already") && !ck_is_file(TMP "/bad.zip") && !ck_is_file(TMP "/bad.zip.tmp"));
        static const char *const unsafe[] = {"../up.txt", "/root.txt", "C:/drive.txt", "a/../../b.txt", "con.txt", ""};
        for (int i = 0; i < 6; i++) {
            out = ck_zip_begin(TMP "/bad.zip");
            CHECK(!ck_zip_add(out, unsafe[i], "x", 1, 0) && strstr(ck_error(), "must stay inside the folder"));
            CHECK(!ck_zip_end(out));
        }
        out = ck_zip_begin(TMP "/bad.zip");
        CHECK(!ck_zip_add_file(out, "x.txt", TMP "/no such file") && ck_missing() && !ck_zip_end(out) && strstr(ck_error(), "no such file"));
        out = ck_zip_begin(TMP "/no such folder/x.zip");
        CHECK(!ck_zip_add(out, "a.txt", "1", 1, 0) && !ck_zip_end(out) && ck_error()[0]);
        out = ck_zip_begin(TMP "/gone.zip");
        CHECK(ck_zip_add(out, "a.txt", "1", 1, 0));
        ck_zip_cancel(out);
        ck_zip_cancel(NULL);
        CHECK(!ck_is_file(TMP "/gone.zip") && !ck_is_file(TMP "/gone.zip.tmp"));
        CHECK(ck_write_file(TMP "/kept.zip", "old", 3)); /* a zip that fails leaves the one that was there */
        out = ck_zip_begin(TMP "/kept.zip");
        CHECK(!ck_zip_add(out, "..", "1", 1, 0) && !ck_zip_end(out) && ck_file_size(TMP "/kept.zip") == 3);
    }
    CTEST("a whole folder, there and back") {
        CHECK(ck_make_dirs(TMP "/tree/sub/deeper") && ck_make_dirs(TMP "/tree/empty"));
        CHECK(ck_write_file(TMP "/tree/top.txt", text, 4000) && ck_write_file(TMP "/tree/sub/mixed.bin", mixed, mixed_len));
        CHECK(ck_write_file(TMP "/tree/sub/deeper/\xce\xb1\xce\xb2.txt", "greek", 5) && ck_write_file(TMP "/tree/sub/zero", "", 0));
        CHECK(ck_zip_folder(TMP "/tree", TMP "/tree.zip", CK_PACK_FAST));
        ck_zip *z = ck_zip_open(TMP "/tree.zip");
        CHECK(z != NULL);
        if (z) {
            CHECK_EQ_INT(ck_zip_count(z), 7); /* four files and three folders */
            int64_t e = entry_at(z, "empty/");
            CHECK(e >= 0 && ck_zip_at(z, (size_t)e)->folder);
            int64_t f = entry_at(z, "sub/mixed.bin");
            CHECK(f >= 0 && ck_zip_at(z, (size_t)f)->changed >= ck_now() - 120); /* the file's own time */
            CHECK(ck_zip_unpack(z, TMP "/back", 0));
            ck_zip_close(z);
        }
        size_t n;
        char *got = ck_read_file(TMP "/back/sub/mixed.bin", &n);
        CHECK(got && n == mixed_len && !memcmp(got, mixed, n));
        free(got);
        CHECK(ck_is_dir(TMP "/back/empty") && ck_file_size(TMP "/back/sub/zero") == 0 && ck_file_size(TMP "/back/top.txt") == 4000);
        CHECK(ck_file_size(TMP "/back/sub/deeper/\xce\xb1\xce\xb2.txt") == 5);
        CHECK(!ck_zip_folder(TMP "/no such folder", TMP "/none.zip", CK_PACK_NORMAL) && !ck_is_file(TMP "/none.zip"));
    }
    CTEST("more entries than the short form counts") {
        ck_zip_new *out = ck_zip_begin(TMP "/many.zip");
        char name[40];
        bool ok = true;
        for (int i = 0; i < 70000 && ok; i++) snprintf(name, sizeof name, "f/%05d.txt", i), ok = ck_zip_add(out, name, name, 11, 1700000000);
        CHECK(ok && ck_zip_end(out));
        ck_zip *z = ck_zip_open(TMP "/many.zip");
        CHECK(z && ck_zip_count(z) == 70000);
        if (z) {
            size_t n;
            char *got = ck_zip_read(z, 69999, 0, &n);
            CHECK(got && n == 11 && !memcmp(got, "f/69999.txt", 11) && ck_zip_at(z, 69999)->changed == 1700000000);
            free(got);
            ck_zip_close(z);
        }
    }
    CTEST("not enough memory is an answer, not the end of the program") {
#if defined(_WIN32) && !defined(CKIT_CHECK_MEMORY)
        size_t len = 96u << 20, n = 1;
        char *big = ck_alloc(len);
        for (size_t i = 0; i + 8 <= len; i += 8) { uint64_t v = i * 0x9E3779B97F4A7C15ull; memcpy(big + i, &v, 8); }
        PROCESS_MEMORY_COUNTERS pm = {.cb = sizeof pm};
        K32GetProcessMemoryInfo(GetCurrentProcess(), &pm, sizeof pm);
        HANDLE job = CreateJobObjectW(NULL, NULL);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION lim = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_PROCESS_MEMORY, .ProcessMemoryLimit = pm.PagefileUsage + (24u << 20)};
        bool set = SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim) && AssignProcessToJobObject(job, GetCurrentProcess());
        CHECK(set);
        void *a = ck_pack_gzip(big, len, CK_PACK_NONE, &n);
        CHECK(!a && !n);
        CHECK_EQ_STR(ck_error(), "Can't pack 100663296 bytes: there is not enough memory");
        void *b = ck_pack_raw(big, len, CK_PACK_FAST, &n);
        CHECK(!b && !n);
        CHECK(ck_make_dirs(TMP));
        ck_zip_new *z = ck_zip_begin(TMP "/big.zip"); /* there it goes in as it is */
        CHECK(ck_zip_add(z, "big.bin", big, len, 0) && ck_zip_end(z));
        CHECK(ck_file_size(TMP "/big.zip") > (int64_t)len);
        lim = (JOBOBJECT_EXTENDED_LIMIT_INFORMATION){0};
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &lim, sizeof lim), CloseHandle(job);
        free(a), free(b);
        b = ck_pack_raw(big, len, CK_PACK_NONE, &n);
        CHECK(b && n > len);
        free(b), free(big);
        ck_remove_tree(TMP);
#else
        CTEST_SKIP("memory limit test uses Windows Job Objects");
#endif
    }
    CTEST("speed (shown, not judged)") {
        static const char *const names[] = {"normal", "fast", "small"};
        size_t big = 0;
        ck_text t = {0};
        while (t.len < 8u << 20) ck_addn(&t, text, text_len), ck_addn(&t, mixed, mixed_len);
        big = t.len;
        for (int level = CK_PACK_NORMAL; level <= CK_PACK_SMALL; level++) {
            size_t n = 0;
            double t0 = ck_seconds();
            free(ck_pack_zlib(t.p, big, (ck_pack_level)level, &n));
            printf("  %s: %.0f MB a second, to %.1f%%\n", names[level], (double)big / (ck_seconds() - t0) / 1e6, 100.0 * (double)n / (double)big);
        }
        ck_text_free(&t);
        ck_remove_tree(TMP);
    }
}

int main(int argc, char **argv) {
    text = ck_read_file(FIX "text.raw", &text_len), mixed = ck_read_file(FIX "mixed.raw", &mixed_len);
    int failed = ctest_run_all(argc, argv);
    free(text), free(mixed);
    return failed;
}
