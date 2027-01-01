#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "ctest.h"
#include "base.h"

#ifdef _WIN32
#include <windows.h>
#else
#include "ckthread.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifndef MAP_ANONYMOUS
#define MAP_ANONYMOUS MAP_ANON
#endif
#endif

static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; }

static bool same_bits(double a, double b) { return memcmp(&a, &b, 8) == 0; }

/* both the number and where it stopped */
static bool like_strtod(const char *s) {
    char *e1, *e2;
    double a = ck_strtod(s, &e1), b = strtod(s, &e2);
    if ((same_bits(a, b) || (isnan(a) && isnan(b))) && e1 == e2) return true;
    printf("  \"%s\": %.17g, end %d; strtod says %.17g, end %d\n", s, a, (int)(e1 - s), b, (int)(e2 - s));
    return false;
}

static bool like_printf(double v, int places) {
    char a[400], b[400];
    int n = ck_fixed_text(v, places, a, sizeof a), m = snprintf(b, sizeof b, "%.*f", places, v);
    if (n == m && strcmp(a, b) == 0) return true;
    printf("  %.17g with %d places: \"%s\", printf says \"%s\"\n", v, places, a, b);
    return false;
}

#ifdef _WIN32
CTEST_SUITE("the test harness") {
    CTEST("a broken DLL fails to load, without a box from Windows") {
        CHECK((GetErrorMode() & 3) == 3);
        const char *dll = "t_base_broken.dll";
        CHECK(ck_write_file(dll, "MZ but not a program", 20));
        double from = ck_seconds();
        CHECK(!LoadLibraryA(".\\t_base_broken.dll") && GetLastError() == ERROR_BAD_EXE_FORMAT);
        CHECK(ck_seconds() - from < 5);
        CHECK(ck_remove(dll));
    }
}
#endif

CTEST_SUITE("measuring") {
    CTEST("memory in use now, and at most") {
        size_t before, now, peak, after, last;
        ck_memory_now(&before, NULL);
        enum { MB64 = 64 << 20 };
#ifdef _WIN32
        char *p = VirtualAlloc(NULL, MB64, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
        CHECK(p != NULL);
        if (p) memset(p, 1, MB64);
        ck_memory_now(&now, &peak);
        VirtualFree(p, 0, MEM_RELEASE);
        ck_memory_now(&after, &last);
        CHECK(before > 0 && now > before + MB64 / 2 && peak >= now && after < now - MB64 / 2 && last >= peak);
#else
        char *p = mmap(NULL, MB64, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        CHECK(p != MAP_FAILED);
        if (p != MAP_FAILED) memset(p, 1, MB64);
        ck_memory_now(&now, &peak);
        if (p != MAP_FAILED) munmap(p, MB64);
        ck_memory_now(&after, &last);
        CHECK(before > 0 && now > before + MB64 / 2 && peak >= now && last >= peak);
        (void)after;
#endif
    }
    CTEST("a file Windows forgets is still the same file") {
        const char *f = "t_base_uncache.bin";
        size_t len = 0;
        CHECK(ck_write_file(f, "still here", 10) && ck_file_uncache(f));
        char *s = ck_read_file(f, &len);
        CHECK(s && len == 10 && strcmp(s, "still here") == 0);
        free(s);
        CHECK(ck_remove(f) && !ck_file_uncache(f) && ck_missing());
        CHECK(!ck_file_uncache(".") && strcmp(ck_reason(), "it is a folder") == 0);
    }
}

CTEST_SUITE("memory") {
    CTEST("zero bytes still give a pointer") {
        void *p = ck_alloc(0), *q = ck_calloc(0, 8);
        CHECK(p && q);
        p = ck_realloc(p, 0);
        CHECK(p != NULL);
        free(p), free(q);
    }
    CTEST("push grows any array") {
        struct { int *v; size_t n, cap; } a = {0};
        for (int i = 0; i < 1000; i++) CK_PUSH(a.v, a.n, a.cap, i);
        CK_PUSH(a.v, a.n, a.cap, a.v[999]);
        CHECK_EQ_INT(a.n, 1001);
        CHECK(a.cap >= a.n);
        int wrong = 0;
        for (int i = 0; i < 1000; i++) wrong += a.v[i] != i;
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(a.v[1000], 999);
        free(a.v);
    }
    CTEST("arena pieces are aligned and never overlap") {
        enum { N = 20000 };
        static unsigned char *p[N];
        static size_t n[N];
        ck_arena a = {0};
        for (int round = 0; round < 3; round++) {
            int wrong = 0;
            for (int i = 0; i < N; i++) {
                n[i] = i % 997 == 0 ? (size_t)(rnd() % 3000000) : (size_t)(rnd() % 200);
                p[i] = ck_arena_alloc(&a, n[i]);
                wrong += !p[i] || ((uintptr_t)p[i] & 15);
                memset(p[i], i & 255, n[i]);
            }
            for (int i = 0; i < N; i++)
                for (size_t k = 0; k < n[i]; k++) wrong += p[i][k] != (i & 255);
            CHECK_EQ_INT(wrong, 0);
            ck_arena_reset(&a);
        }
        CHECK_EQ_STR(ck_arena_strdup(&a, "hello"), "hello");
        CHECK_EQ_STR(ck_arena_strndup(&a, "hello", 2), "he");
        ck_arena_free(&a);
        CHECK(!a.blocks && !a.at);
        ck_arena_reset(&a);
        ck_arena_free(&a);
    }
}

CTEST_SUITE("text") {
    CTEST("building") {
        ck_text t = {0};
        CHECK_EQ_STR(ck_cstr(&t), "");
        ck_reserve(&t, 0);
        CHECK_EQ_STR(t.p, "");
        ck_add(&t, "a"), ck_addc(&t, 'b'), ck_addn(&t, "cdef", 2);
        ck_addf(&t, " %d %s ", 42, "x"), ck_add_int(&t, -7), ck_addc(&t, ' '), ck_add_fixed(&t, 2.345, 1), ck_add_cp(&t, 0x3042);
        CHECK_EQ_STR(t.p, "abcd 42 x -7 2.3\xE3\x81\x82");
        CHECK_EQ_INT(t.len, strlen(t.p));
        ck_text_clear(&t);
        CHECK_EQ_STR(ck_cstr(&t), "");
        ck_add(&t, "kept");
        char *s = ck_take(&t);
        CHECK_EQ_STR(s, "kept");
        CHECK(!t.p && !t.len && !t.cap);
        free(s);
        s = ck_take(&t);
        CHECK_EQ_STR(s, "");
        free(s);
        ck_text_free(&t);
    }
    CTEST("every length around a growth step") {
        int wrong = 0;
        static char big[300];
        for (int n = 0; n < 299; n++) {
            memset(big, 'x', sizeof big), big[n] = 0;
            for (int before = 0; before < 70; before++) {
                ck_text t = {0}, u = {0};
                for (int i = 0; i < before; i++) ck_addc(&t, '-'), ck_addc(&u, '-');
                ck_addf(&t, "%s", big), ck_add(&u, big);
                wrong += t.len != (size_t)(before + n) || strcmp(ck_cstr(&t), ck_cstr(&u)) || t.len != u.len || (t.p && t.cap <= t.len);
                ck_text_free(&t), ck_text_free(&u);
            }
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("adding a text to itself") {
        ck_text t = {0};
        ck_add(&t, "ab");
        for (int i = 0; i < 10; i++) ck_addn(&t, t.p, t.len);
        CHECK_EQ_INT(t.len, 2048);
        CHECK(strspn(t.p, "ab") == 2048 && t.p[2046] == 'a' && t.p[2047] == 'b');
        ck_text_free(&t);
    }
    CTEST("a very long number grows the text") {
        ck_text t = {0};
        ck_add(&t, "n="), ck_add_fixed(&t, 1e300, 2);
        char b[400];
        snprintf(b, sizeof b, "n=%.2f", 1e300);
        CHECK_EQ_STR(t.p, b);
        ck_text_free(&t);
    }
    CTEST("format, list, starts and ends") {
        char *s = ck_format("%s-%03d", "id", 7);
        CHECK_EQ_STR(s, "id-007");
        ck_list l = {0};
        ck_list_add(&l, "one"), ck_list_give(&l, s);
        CHECK_EQ_INT(l.n, 2);
        CHECK(ck_list_has(&l, "id-007") && !ck_list_has(&l, "id"));
        ck_list_add(&l, "three");
        ck_list_remove(&l, 3); /* there is none */
        CHECK(l.n == 3);
        ck_list_remove(&l, 1);
        CHECK(l.n == 2 && strcmp(l.v[0], "one") == 0 && strcmp(l.v[1], "three") == 0);
        ck_list_remove(&l, 1);
        ck_list_remove(&l, 0);
        ck_list_remove(&l, 0);
        CHECK(l.n == 0);
        ck_list_add(&l, "again");
        CHECK(l.n == 1 && strcmp(l.v[0], "again") == 0);
        ck_list_free(&l);
        CHECK(!l.v && !l.n && !l.cap);
        CHECK(ck_starts("photo.png", "photo") && ck_starts("a", "") && !ck_starts("a", "ab"));
        CHECK(ck_ends("photo.png", ".png") && !ck_ends("png", ".png"));
    }
    CTEST("splitting, joining, trimming and replacing") {
        ck_list l = {0};
        ck_split(&l, "a,,b", ",");
        CHECK(l.n == 3 && !strcmp(l.v[0], "a") && !strcmp(l.v[1], "") && !strcmp(l.v[2], "b"));
        ck_split(&l, "one", ", "), ck_split(&l, "", ","), ck_split(&l, "x, y, ", ", "), ck_split(&l, "whole", "");
        CHECK(l.n == 9 && !strcmp(l.v[3], "one") && !strcmp(l.v[4], "") && !strcmp(l.v[5], "x") && !strcmp(l.v[7], "") && !strcmp(l.v[8], "whole"));
        char *j = ck_join_list(&l, "|");
        CHECK_EQ_STR(j, "a||b|one||x|y||whole");
        free(j), ck_list_free(&l);
        j = ck_join_list(&l, ", ");
        CHECK_EQ_STR(j, "");
        free(j);

        ck_split_lines(&l, "first\r\nsecond\n\nlast");
        CHECK(l.n == 4 && !strcmp(l.v[0], "first") && !strcmp(l.v[1], "second") && !strcmp(l.v[2], "") && !strcmp(l.v[3], "last"));
        ck_list_free(&l);
        ck_split_lines(&l, "one\n"), ck_split_lines(&l, ""), ck_split_lines(&l, "\r\n");
        CHECK(l.n == 2 && !strcmp(l.v[0], "one") && !strcmp(l.v[1], ""));
        ck_list_free(&l);

        char *t = ck_trim(" \t a b \r\n");
        CHECK_EQ_STR(t, "a b");
        free(t), t = ck_trim(" \n "); CHECK_EQ_STR(t, ""); free(t), t = ck_trim("x"); CHECK_EQ_STR(t, "x"); free(t);

        char *r = ck_replace("a-b-c", "-", " and ");
        CHECK_EQ_STR(r, "a and b and c");
        free(r), r = ck_replace("aaa", "aa", "b"); CHECK_EQ_STR(r, "ba");
        free(r), r = ck_replace("same", "x", "y"); CHECK_EQ_STR(r, "same");
        free(r), r = ck_replace("same", "", "y"); CHECK_EQ_STR(r, "same");
        free(r), r = ck_replace("gone gone", "gone", ""); CHECK_EQ_STR(r, " ");
        free(r);
    }
    CTEST("text into a fixed buffer says when it was cut") {
        char b[8];
        memset(b, 'x', sizeof b);
        CHECK(CK_FMT(b, "%s-%d", "ab", 12) && !strcmp(b, "ab-12"));
        CHECK(CK_FMT(b, "%s", "1234567") && !strcmp(b, "1234567"));
        CHECK(!CK_FMT(b, "%s", "12345678") && !strcmp(b, "1234567"));
        CHECK_EQ_STR(ck_error(), "\"1234567...\" does not fit in 8 bytes");
        CHECK(CK_COPY(b, "") && !b[0] && CK_COPY(b, "1234567") && !strcmp(b, "1234567"));
        CHECK(!CK_COPY(b, "123456789") && !strcmp(b, "1234567"));
        /* never half a character: the cut falls inside the three bytes of the second one */
        CHECK(!CK_COPY(b, "12345\xE3\x81\x82\xE3\x81\x84") && !strcmp(b, "12345"));
        CHECK(!CK_FMT(b, "123%s", "\xE3\x81\x82\xE3\x81\x84") && !strcmp(b, "123\xE3\x81\x82"));
        CHECK(!CK_COPY(b, "1234\xE3\x81\x82\xE3\x81\x84") && !strcmp(b, "1234\xE3\x81\x82"));
        char one[1] = {'x'}, guard[3] = {'a', 'b', 'c'};
        CHECK(!CK_COPY(one, "y") && !one[0] && CK_COPY(one, ""));
        CHECK(!ck_fmt(guard, 2, "%d", 123) && guard[0] == '1' && !guard[1] && guard[2] == 'c'); /* nothing past cap */
        CHECK(!ck_copy(guard, 0, "x") && guard[0] == '1');
    }
}

CTEST_SUITE("time") {
    CTEST("goes forward, in seconds") {
#ifdef _WIN32
        ULONGLONG a = GetTickCount64();
#else
        struct timespec a;
        clock_gettime(CLOCK_REALTIME, &a);
#endif
        double t = ck_seconds(), last = t;
        int back = 0;
        while (ck_seconds() - t < 0.1) {
            double now = ck_seconds();
            back += now < last;
            last = now;
        }
        CHECK_EQ_INT(back, 0);
#ifdef _WIN32
        ULONGLONG ms = GetTickCount64() - a;
        CHECK(ms >= 80); /* Windows' other clock moves in steps of 16 ms. No upper limit: the PC can be busy */
#else
        struct timespec b;
        clock_gettime(CLOCK_REALTIME, &b);
        double elapsed = (double)(b.tv_sec - a.tv_sec) + (double)(b.tv_nsec - a.tv_nsec) * 1e-9;
        CHECK(elapsed >= 0.08);
#endif
    }
}

CTEST_SUITE("UTF-8") {
    CTEST("every character there and back, the same as Windows") {
        int wrong = 0;
        for (uint32_t c = 1; c <= 0x10FFFF; c++) {
            if (c >= 0xD800 && c < 0xE000) continue;
            char b[5] = {0};
            int n = ck_utf8_put(c, b);
            const char *p = b;
            wrong += ck_utf8_next(&p) != c || p != b + n || ck_utf8_next(&p) != 0 || p != b + n;
#ifdef _WIN32
            char w8[5] = {0};
            wchar_t w[2] = {(wchar_t)c, 0};
            if (c > 0xFFFF) w[0] = (wchar_t)(0xD7C0 + (c >> 10)), w[1] = (wchar_t)(0xDC00 | (c & 0x3FF));
            int m = WideCharToMultiByte(CP_UTF8, 0, w, c > 0xFFFF ? 2 : 1, w8, 4, NULL, NULL);
            wrong += m != n || memcmp(b, w8, (size_t)n);
#endif
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("broken text gives the stand-in character and never runs past the end") {
        static const char *const bad[] = {"\x80", "\xC0\x80", "\xC1\xBF", "\xE0\x80\x80", "\xED\xA0\x80", "\xF0\x80\x80\x80",
                                          "\xF4\x90\x80\x80", "\xF5\x80\x80\x80", "\xFF", "\xE3\x81", "\xF0\x9F\x98", "\xC3"};
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
            size_t n = strlen(bad[i]), seen = 0;
            const char *p = bad[i];
            for (uint32_t c; (c = ck_utf8_next(&p)) != 0; seen++) CHECK_EQ_INT(c, CK_BAD_CHAR);
            CHECK_EQ_INT(seen, n);
            CHECK(p == bad[i] + n);
        }
        const char *p = "\xE3" "a";
        CHECK_EQ_INT(ck_utf8_next(&p), CK_BAD_CHAR);
        CHECK_EQ_INT(ck_utf8_next(&p), 'a');
        /* with a length: a NUL counts, and a character the end cuts off is not read past it */
        const char *n = "a\0\xC3\xA9\0\0\0\0\xF0\x9F\x98\x80", *end = n + 11;
        static const uint32_t want[] = {'a', 0, 0xE9, 0, 0, 0, 0, CK_BAD_CHAR, CK_BAD_CHAR, CK_BAD_CHAR};
        size_t k = 0;
        for (; n < end && k < 10; k++) CHECK_EQ_INT(ck_utf8_next_n(&n, end), want[k]);
        CHECK(k == 10 && n == end);
        CHECK(ck_utf8_next_n(&n, end + 1) == CK_BAD_CHAR && n == end + 1);
        char b[4];
        CHECK_EQ_INT(ck_utf8_put(0xD800, b), 3);
        CHECK(memcmp(b, "\xEF\xBF\xBD", 3) == 0);
        CHECK_EQ_INT(ck_utf8_put(0x110000, b), 3);
    }
    CTEST("wide and back, and counting") {
        const char *s = "a\xC3\xA9\xE3\x81\x82\xF0\x9F\x98\x80";
        wchar_t *w = ck_wide(s);
        char *back = ck_narrow(w);
        CHECK_EQ_INT(wcslen(w), sizeof(wchar_t) == 2 ? 5 : 4);
        CHECK_EQ_STR(back, s);
        CHECK_EQ_INT(ck_utf8_count(s), 4);
        free(w), free(back);
        w = ck_wide(""), back = ck_narrow(w);
        CHECK(!w[0] && !back[0]);
        free(w), free(back);
    }
}

#define DIR_NAME "tests/bin/base_tmp"
#define ODD "\xE3\x81\x82 \xC3\xA9 \xF0\x9F\x98\x80"

static void drop_dir(const char *path) {
#ifdef _WIN32
    wchar_t *w = ck_wide_path(path);
    RemoveDirectoryW(w);
    free(w);
#else
    rmdir(path);
#endif
}

static void check_files_in(const char *dir, const char *big) {
    char *f = ck_format("%s/%s.txt", dir, ODD), *g = ck_format("%s/copy.bin", dir), *tmp = ck_format("%s.tmp", f);
    ck_remove(f), ck_remove(g);
    CHECK(ck_make_dirs(dir) && ck_is_dir(dir) && !ck_is_file(dir));
    CHECK(ck_make_dirs(dir));
    CHECK(!ck_is_file(f) && !ck_is_dir(f) && ck_file_size(f) == -1 && !ck_read_file(f, NULL) && !ck_remove(f));
    size_t n = 99;
    CHECK(ck_write_file(f, "", 0));
    char *s = ck_read_file(f, &n);
    CHECK(s && !n && !s[0]);
    free(s);
    CHECK(ck_write_file(f, "a\r\n\0b", 5) && ck_file_size(f) == 5 && ck_is_file(f));
    s = ck_read_file(f, &n);
    CHECK(s && n == 5 && memcmp(s, "a\r\n\0b", 6) == 0);
    free(s);
    s = ck_read_file_max(f, 5, &n);
    CHECK(s && n == 5 && memcmp(s, "a\r\n\0b", 6) == 0);
    free(s);
    CHECK(!ck_read_file_max(f, 4, &n) && strcmp(ck_reason(), "it is larger than 4 bytes") == 0 && !ck_missing());
    s = ck_read_file_max(f, 256 << 20, NULL);
    CHECK(s != NULL);
    free(s);
    CHECK(ck_replace_file(f, "new", 3) && !ck_is_file(tmp));
    CHECK(ck_replace_file(g, "first", 5));
    CHECK(ck_copy_file(f, g));
    s = ck_read_file(g, NULL);
    CHECK_EQ_STR(s, "new");
    free(s);
    FILE *h = ck_fopen(f, "ab");
    CHECK(h != NULL);
    if (h) fputs("er", h), fclose(h);
    s = ck_read_file(f, NULL);
    CHECK_EQ_STR(s, "newer");
    free(s);
    CHECK(!ck_make_dirs(f)); /* a file is in the way */
    if (big) { /* all of it zeros nobody wrote, so it takes a moment and no room */
#ifdef _WIN32
        HANDLE z = CreateFileA(big, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, 0, NULL);
        DWORD got;
        DeviceIoControl(z, FSCTL_SET_SPARSE, NULL, 0, NULL, 0, &got, NULL);
        SetFilePointerEx(z, (LARGE_INTEGER){.QuadPart = 4294967301}, NULL, FILE_BEGIN);
        CHECK(SetEndOfFile(z));
        CloseHandle(z);
#else
        int z = open(big, O_WRONLY | O_CREAT | O_TRUNC, 0644);
        CHECK(z >= 0 && ftruncate(z, (off_t)4294967301LL) == 0);
        if (z >= 0) close(z);
#endif
        CHECK(ck_file_size(big) == 4294967301LL && !ck_read_file_max(big, 512 << 20, NULL));
        CHECK_EQ_STR(ck_reason(), "it is larger than 512 MB");
        CHECK(ck_remove(big));
    }
    CHECK(ck_remove(f) && ck_remove(g) && !ck_is_file(f));
    free(f), free(g), free(tmp);
}

CTEST_SUITE("files") {
    CTEST("odd names") {
        check_files_in(DIR_NAME "/" ODD, DIR_NAME "/big");
#ifdef _WIN32
        check_files_in(DIR_NAME "\\" ODD "\\", NULL);
#else
        check_files_in(DIR_NAME "/" ODD "/", NULL);
#endif
        drop_dir(DIR_NAME "/" ODD);
    }
    CTEST("paths over 260 characters") {
        ck_text t = {0};
        ck_add(&t, DIR_NAME);
        size_t at[12];
        for (int i = 0; i < 12; i++) at[i] = t.len, ck_addf(&t, "/%02d a folder with a long name", i);
        CHECK(t.len > 300);
        check_files_in(t.p, NULL);
        for (int i = 11; i >= 0; i--) drop_dir(t.p), t.p[at[i]] = 0;
        CHECK(!ck_is_dir(DIR_NAME "/00 a folder with a long name"));
        ck_text_free(&t);
    }
    CTEST("every length around the limit") {
        for (int n = 200; n < 280; n++) {
            char name[300];
            memset(name, 'n', sizeof name), name[200] = 0;
            char *dir = ck_format("%s/%.*s", DIR_NAME, n - 80 > 0 ? n - 80 : 1, name), *f = ck_format("%s/f", dir);
            CHECK(ck_make_dirs(dir) && ck_write_file(f, "x", 1) && ck_file_size(f) == 1 && ck_remove(f));
            drop_dir(dir);
            CHECK(!ck_is_dir(dir));
            free(dir), free(f);
        }
    }
    CTEST("a failed save leaves the old file alone") {
        const char *f = DIR_NAME "/kept.txt";
        CHECK(ck_make_dirs(DIR_NAME) && ck_replace_file(f, "old", 3));
#ifdef _WIN32
        wchar_t *w = ck_wide_path(f);
        HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(!ck_replace_file(f, "new", 3) && !ck_is_file(DIR_NAME "/kept.txt.tmp"));
        CloseHandle(h), free(w);
        char *s = ck_read_file(f, NULL);
        CHECK_EQ_STR(s, "old");
        free(s);
#endif
        CHECK(ck_remove(f));
        CHECK(!ck_replace_file(DIR_NAME "/no such folder/f", "x", 1));
#ifdef _WIN32
        CHECK(!ck_make_dirs("?:/x") && ck_make_dirs(""));
#else
        CHECK(ck_make_dirs(""));
#endif
        CHECK(ck_read_file(DIR_NAME, NULL) == NULL);
        drop_dir(DIR_NAME);
    }
}

CTEST_SUITE("numbers") {
    CTEST("reading: special shapes like strtod") {
        static const char *const s[] = {"0", "-0", "+0", "0.0", "-0.000", "1", "+1", "-1", "  12.5", "\t\n\v\f\r 3", "1.", ".5", "-.5", ".", "-", "+", "", " ", "abc", "e5",
            ".e5", "1e", "1e+", "1e-", "1ex", "1e5", "1E5", "1e+05", "1e-05x", "1.5abc", "1,5", "1 2", "--1", "+-1", "inf", "-inf", "INFINITY", "infx", "nan", "0x10", "0x", "0x1p3", "00012", "00.5", "0.00001234",
            "1e22", "1e23", "1e27", "1e28", "1e-27", "1e-28", "9007199254740992", "9007199254740993", "9007199254740992.5", "9007199254740993e1", "9007199254740993e-1", "1e308", "1.8e308", "1e309", "-1e309", "1e-307", "4.9e-324",
            "2e-324", "1e-400", "1e99999999999", "1e-99999999999", "0e99999999999", "9999999999999999999", "99999999999999999999", "18446744073709551615", "18446744073709551616", "0.1", "0.30000000000000004",
            "123456789012345678901234567890", "0.00000000000000000000000000000000000001", "1000000000000000000000000000000", "8.5e27", "9999999999999999999e27", "9999999999999999999e-27", "1..2", "1.2.3", "1e5.5", "1e0x"};
        for (size_t i = 0; i < sizeof s / sizeof *s; i++) CHECK(like_strtod(s[i]));
        CHECK(ck_strtod("2.5x", NULL) == 2.5);
    }
    CTEST("reading: what 17 digits print comes back the same") {
        int wrong = 0;
        for (int i = 0; i < 300000; i++) {
            uint64_t b = rnd();
            double v, w;
            char t[64];
            memcpy(&v, &b, 8);
            if (!isfinite(v)) continue;
            snprintf(t, sizeof t, "%.17g", v);
            wrong += !same_bits(ck_strtod(t, NULL), v);
            w = ((double)(int64_t)rnd() / 9223372036854775808.0) * pow(10, (int)(rnd() % 40) - 20);
            snprintf(t, sizeof t, i & 1 ? "%.17g" : "%.16e", w);
            wrong += !same_bits(ck_strtod(t, NULL), w);
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("reading: random digits like strtod") {
        int wrong = 0;
        for (int i = 0; i < 300000 && wrong < 5; i++) {
            char t[80];
            int n = 1 + (int)(rnd() % 21), o = 0, dot = (int)(rnd() % 24);
            if (rnd() & 1) t[o++] = '-';
            for (int k = 0; k < n; k++) {
                if (k == dot) t[o++] = '.';
                t[o++] = (char)('0' + rnd() % 10);
            }
            t[o] = 0;
            if (rnd() & 1) snprintf(t + o, 20, "e%d", (int)(rnd() % 70) - 35);
            wrong += !like_strtod(t);
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("reading: just beside and exactly halfway between two numbers") {
        int wrong = 0;
        for (int i = 0; i < 200000 && wrong < 5; i++) { /* m + 1/2 steps, as whole numbers and divided by powers of ten */
            uint64_t m = (1ull << 53 | rnd() >> 11) * 2 + 1;
            char t[64];
            for (int k = -1; k <= 1; k++) {
                int zeros = (int)(rnd() % 28);
                snprintf(t, sizeof t, "%llue%d", (unsigned long long)(m + (uint64_t)(int64_t)k), -zeros);
                wrong += !like_strtod(t);
                snprintf(t, sizeof t, "%llue%d", (unsigned long long)(m + (uint64_t)(int64_t)k), zeros);
                wrong += !like_strtod(t);
            }
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("whole numbers like printf") {
        static const int64_t v[] = {0, 9, 10, 99, 100, -1, -10, INT64_MAX, INT64_MIN, INT64_MIN + 1};
        char a[21], b[32];
        int wrong = 0;
        for (int i = 0; i < 300000; i++) {
            int64_t x = i < 10 ? v[i] : (int64_t)rnd() >> (rnd() % 64);
            int n = ck_int_text(x, a);
            wrong += n != snprintf(b, sizeof b, "%lld", (long long)x) || strcmp(a, b);
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("fixed decimals like printf") {
        static const double v[] = {0.0, -0.0, 0.5, 1.5, 2.5, -0.5, 0.25, 0.75, 0.125, 0.375, 1e-5, -0.04, 0.05, 0.15, 1.005, 999.995, 9.5, 99.5, 0.999999999, 4.9e-324, 2.2250738585072014e-308,
            9007199254740991.0, 9007199254740992.0, 9007199254740994.0, 4503599627370495.5, 18446744073709551615.0, 1e19, 1e22, 1e300, 1.7976931348623157e308, INFINITY, -INFINITY};
        int wrong = 0;
        for (size_t i = 0; i < sizeof v / sizeof *v; i++)
            for (int p = 0; p <= 12; p++) wrong += !like_printf(v[i], p);
        CHECK_EQ_INT(wrong, 0);
        for (int i = 0; i < 400000 && wrong < 5; i++) {
            uint64_t b = rnd();
            double any;
            memcpy(&any, &b, 8);
            int p = (int)(rnd() % 10);
            if (isfinite(any)) wrong += !like_printf(any, p);
            wrong += !like_printf((double)(int64_t)rnd() / (double)(1ull << (rnd() % 63)), p);
            wrong += !like_printf((double)((int64_t)rnd() >> (30 + rnd() % 30)) / 1024, p); /* many exact ties */
            wrong += !like_printf((double)(int64_t)(rnd() % 200000000) / 1000 - 100000, p);
        }
        CHECK_EQ_INT(wrong, 0);
        char t[5];
        CHECK_EQ_INT(ck_fixed_text(123.456, 2, t, sizeof t), 6);
        CHECK_EQ_STR(t, "123.");
        CHECK_EQ_INT(ck_fixed_text(1.5, 1, NULL, 0), 3);
    }
}

/* a failure, its words, and whether it only means "not there" */
#define FAILS(call, words, gone)                                             \
    do {                                                                     \
        CHECK(!(call));                                                      \
        CHECK_EQ_STR(ck_error(), words);                                     \
        CHECK(ck_missing() == (gone));                                       \
    } while (0)

#ifdef _WIN32
static DWORD WINAPI other_thread(void *arg) {
    *(bool *)arg = !ck_error()[0] && !ck_missing() && !ck_fail("theirs");
    return 0;
}
#else
static void other_thread(void *arg) {
    *(bool *)arg = !ck_error()[0] && !ck_missing() && !ck_fail("theirs");
}
#endif

CTEST_SUITE("reasons") {
    CTEST("files say why") {
        const char *f = DIR_NAME "/why.txt", *no = DIR_NAME "/none.txt", *deep = DIR_NAME "/none/x.txt";
        CHECK(ck_make_dirs(DIR_NAME) && ck_write_file(f, "x", 1));
        FAILS(ck_read_file(no, NULL), "Can't open " DIR_NAME "/none.txt: it isn't there", true);
        FAILS(ck_read_file(DIR_NAME, NULL), "Can't open " DIR_NAME ": it is a folder", false);
        FAILS(ck_fopen(no, "rb"), "Can't open " DIR_NAME "/none.txt: it isn't there", true);
        FAILS(ck_remove(no), "Can't delete " DIR_NAME "/none.txt: it isn't there", true);
        FAILS(ck_file_size(no) >= 0, "Can't read " DIR_NAME "/none.txt: it isn't there", true);
        FAILS(ck_file_size(DIR_NAME) >= 0, "Can't read " DIR_NAME ": it is a folder", false);
        FAILS(ck_copy_file(no, f), "Can't copy " DIR_NAME "/none.txt to " DIR_NAME "/why.txt: it isn't there", true);
        FAILS(ck_write_file(DIR_NAME, "", 0), "Can't write " DIR_NAME ": it is a folder", false);
        FAILS(ck_make_dirs(f), "Can't make the folder " DIR_NAME "/why.txt: that name is already taken", false);
#ifdef _WIN32
        FAILS(ck_read_file(deep, NULL), "Can't open " DIR_NAME "/none/x.txt: its folder isn't there", true);
        FAILS(ck_write_file(deep, "", 0), "Can't write " DIR_NAME "/none/x.txt: its folder isn't there", true);
        FAILS(ck_replace_file(deep, "", 0), "Can't write " DIR_NAME "/none/x.txt: its folder isn't there", true);
        FAILS(ck_make_dirs(DIR_NAME "/a|b/c"), "Can't make the folder " DIR_NAME "/a|b/c: that is not a possible name", false);

        wchar_t *w = ck_wide_path(f);
        HANDLE h = CreateFileW(w, GENERIC_READ, 0, NULL, OPEN_EXISTING, 0, NULL);
        FAILS(ck_read_file(f, NULL), "Can't open " DIR_NAME "/why.txt: another program is using it", false);
        FAILS(ck_write_file(f, "", 0), "Can't write " DIR_NAME "/why.txt: another program is using it", false);
        FAILS(ck_remove(f), "Can't delete " DIR_NAME "/why.txt: another program is using it", false);
        CloseHandle(h);
        SetFileAttributesW(w, FILE_ATTRIBUTE_READONLY);
        FAILS(ck_replace_file(f, "", 0), "Can't write " DIR_NAME "/why.txt: Windows doesn't allow it (it may be read-only, or need more rights)", false);
        SetFileAttributesW(w, FILE_ATTRIBUTE_NORMAL);
        free(w);
        CHECK(ck_is_file(f) && ck_remove(f) && !ck_is_file(f));
        CHECK(ck_starts(ck_error(), "Can't write ")); /* a question or a success changes nothing */
#else
        FAILS(ck_read_file(deep, NULL), "Can't open " DIR_NAME "/none/x.txt: it isn't there", true);
        FAILS(ck_write_file(deep, "", 0), "Can't write " DIR_NAME "/none/x.txt: it isn't there", true);
        FAILS(ck_replace_file(deep, "", 0), "Can't write " DIR_NAME "/none/x.txt: it isn't there", true);
        CHECK(ck_is_file(f) && ck_remove(f) && !ck_is_file(f));
        CHECK(ck_starts(ck_error(), "Can't write ")); /* a question or a success changes nothing */
#endif
        drop_dir(DIR_NAME);
    }
    CTEST("a reason of one's own") {
        FAILS(ck_fail("%s has no price", "AAPL"), "AAPL has no price", false);
        CHECK_EQ_STR(ck_reason(), "AAPL has no price"); /* it has no parts */
        FAILS(ck_fail("Can't start: %s", ck_error()), "Can't start: AAPL has no price", false);
#ifdef _WIN32
        unsigned long full_code = 112;
#else
        unsigned long full_code = ENOSPC;
#endif
        FAILS(ck_fail_code(full_code, "Can't save %s", ck_error()), "Can't save Can't start: AAPL has no price: the disk is full", false);
        CHECK_EQ_STR(ck_reason(), "the disk is full");
        FAILS(ck_fail_why(ck_reason(), "a: %s", ck_reason()), "a: the disk is full: the disk is full", false);
        CHECK_EQ_STR(ck_reason(), "the disk is full");
        CHECK(!ck_read_file("C:\\a: b\\c", NULL) && !strstr(ck_reason(), "b\\c")); /* not just what follows the first ": " */
        CHECK(!ck_read_file("tests", NULL) && strcmp(ck_reason(), "it is a folder") == 0);
        ck_text lots = {0};
        while (lots.len < 3000) ck_add(&lots, "long/");
        CHECK(!ck_fail_why("the end", "%s", lots.p) && strlen(ck_error()) == 1023 && strcmp(ck_reason(), "the end") == 0); /* also when there is no room for it above */
        ck_text_free(&lots);
#ifdef _WIN32
        ck_fail_code(1223, "x"); /* in Windows' language, so only its frame is known */
        CHECK(ck_starts(ck_error(), "x: ") && ck_ends(ck_error(), " (Windows error 1223)") && !strchr(ck_error(), '\n'));
        FAILS(ck_fail_code(999999, "x"), "x: Windows error 999999", false);
#else
        ck_fail_code(EINVAL, "x");
        CHECK(ck_starts(ck_error(), "x: ") && strstr(ck_error(), "error ") && !strchr(ck_error(), '\n'));
#endif
        for (int pad = 0; pad < 4; pad++) { /* far too long: cut at the end of a character */
            ck_text t = {0};
            for (int i = 0; i < pad; i++) ck_addc(&t, 'x');
            while (t.len < 3000) ck_add_cp(&t, 0x3042);
            ck_fail("%s", t.p);
            size_t n = strlen(ck_error());
            CHECK(n > 1015 && n < 1024 && (n - (size_t)pad) % 3 == 0 && memcmp(ck_error(), t.p, n) == 0);
            ck_text_free(&t);
        }
    }
    CTEST("each thread has its own") {
        bool ok = false;
#ifdef _WIN32
        ck_fail_code(2, "mine");
        HANDLE t = CreateThread(NULL, 0, other_thread, &ok, 0, NULL);
        WaitForSingleObject(t, INFINITE), CloseHandle(t);
#else
        ck_fail_code(ENOENT, "mine");
        ck_thread *t = ck_thread_start(other_thread, &ok, 0);
        ck_thread_join(t);
#endif
        CHECK(ok && ck_missing());
        CHECK_EQ_STR(ck_error(), "mine: it isn't there");
    }
}

CTEST_SUITE("strict numbers") {
    CTEST("numbers") {
        static const struct { const char *s; double v; } good[] = {{"0", 0}, {"12", 12}, {" -0.5\t\r\n", -0.5}, {"+3", 3}, {"1e3", 1000}, {".5", .5},
            {"5.", 5}, {"-.25", -.25}, {"123456789012345678901234567890", 123456789012345678901234567890.0}, {"1e-400", 0}, {"00012.50", 12.5}};
        static const char *bad[] = {"", "  ", "n/a", "12,5", "1,234", "12 5", "12x", "x12", "1e", "1e+", "--1", "+-1", "- 1", ".", "-", "+.", "e5", "0x10", "-0X1p3", "nan", "inf",
            "-Infinity", "1.2.3", "$5", "5%", "\xEF\xBC\x91"};
        for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
            double v = 77;
            CHECK(ck_parse_num(good[i].s, &v) && v == good[i].v);
        }
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
            double v = 77;
            if (ck_parse_num(bad[i], &v) || v != 77) { printf("  took \"%s\"\n", bad[i]); CHECK(false); }
        }
        double v = 77;
        FAILS(ck_parse_num("12,5", &v), "\"12,5\" is not a number", false);
        FAILS(ck_parse_num(" ", &v), "There should be a number, but it is empty", false);
        FAILS(ck_parse_num("-1e999", &v), "\"-1e999\" is too large", false);
        CHECK(v == 77);
    }
    CTEST("whole numbers") {
        static const struct { const char *s; int64_t v; } good[] = {{"0", 0}, {"-0", 0}, {" 42 ", 42}, {"+7", 7}, {"-12", -12}, {"007", 7},
            {"9223372036854775807", INT64_MAX}, {"-9223372036854775808", INT64_MIN}};
        static const char *bad[] = {"", " ", "1.0", "1.5", ".5", "1e3", "12x", "x", "1 2", "-", "--1", "0x10",
            "9223372036854775808", "-9223372036854775809", "18446744073709551616", "18446744073709551617", "99999999999999999999999999"};
        for (size_t i = 0; i < sizeof good / sizeof *good; i++) {
            int64_t v = 77;
            CHECK(ck_parse_int(good[i].s, INT64_MIN, INT64_MAX, &v) && v == good[i].v);
        }
        for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
            int64_t v = 77;
            if (ck_parse_int(bad[i], INT64_MIN, INT64_MAX, &v) || v != 77) { printf("  took \"%s\"\n", bad[i]); CHECK(false); }
        }
        int64_t v = 77;
        CHECK(ck_parse_int("1", 1, 64, &v) && v == 1 && ck_parse_int("64", 1, 64, &v) && v == 64);
        FAILS(ck_parse_int("0", 1, 64, &v), "\"0\" should be from 1 to 64", false);
        FAILS(ck_parse_int("65", 1, 64, &v), "\"65\" should be from 1 to 64", false);
        FAILS(ck_parse_int("1.5", 1, 64, &v), "\"1.5\" is not a whole number", false);
        CHECK(v == 64);
    }
}

CTEST_MAIN()
