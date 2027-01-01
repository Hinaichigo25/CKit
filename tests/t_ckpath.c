#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "ctest.h"
#include "ckpath.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#endif

#define DIR_NAME "tests/bin/path_tmp"
#define ODD "\xE3\x81\x82 \xC3\xA9 \xF0\x9F\x98\x80"

/* checks a text the caller frees */
#define GIVES(call, want)          \
    do {                           \
        char *got_ = (call);       \
        CHECK_EQ_STR(got_, want);  \
        free(got_);                \
    } while (0)

static void drop_dir(const char *path) {
#ifdef _WIN32
    wchar_t *w = ck_wide_path(path);
    RemoveDirectoryW(w);
    free(w);
#else
    rmdir(path);
#endif
}

CTEST_SUITE("pieces of a path") {
    CTEST("name, folder, ending") {
        static const struct { const char *path, *folder, *name, *ext; } t[] = {
            {"D:\\Music\\song.mp3", "D:\\Music", "song.mp3", ".mp3"}, {"D:/Music/a.b.FLAC", "D:/Music", "a.b.FLAC", ".FLAC"},
            {"song.mp3", "", "song.mp3", ".mp3"}, {"", "", "", ""}, {"a\\", "a", "", ""}, {"a\\\\b", "a", "b", ""}, {"a.b\\c", "a.b", "c", ""},
#ifdef _WIN32
            {"D:\\song", "D:\\", "song", ""}, {"D:\\", "D:\\", "", ""}, {"D:x.y", "D:", "x.y", ".y"},
            {"\\x", "\\", "x", ""}, {"\\\\pc\\share\\f.txt", "\\\\pc\\share\\", "f.txt", ".txt"}, {"\\\\pc\\share\\d\\f", "\\\\pc\\share\\d", "f", ""}, {"\\\\pc\\share", "\\\\pc\\share", "", ""},
#else
            {"/Music/song.mp3", "/Music", "song.mp3", ".mp3"}, {"/song", "/", "song", ""}, {"/", "/", "", ""}, {"/a/b/", "/a/b", "", ""},
#endif
            {".gitignore", "", ".gitignore", ""}, {"..a", "", "..a", ""}, {".a.txt", "", ".a.txt", ".txt"}, {"a.", "", "a.", "."}, {"x\\..", "x", "..", ""}, {ODD "/" ODD ".png", ODD, ODD ".png", ".png"}};
        for (size_t i = 0; i < sizeof t / sizeof *t; i++) {
            GIVES(ck_folder(t[i].path), t[i].folder);
            CHECK_EQ_STR(ck_name(t[i].path), t[i].name);
            CHECK_EQ_STR(ck_ext(t[i].path), t[i].ext);
        }
    }
    CTEST("join") {
#ifdef _WIN32
        static const char *t[][3] = {{"D:\\a", "b", "D:\\a\\b"}, {"D:\\", "b", "D:\\b"}, {"a/", "b/c", "a/b/c"}, {"", "b", "b"}, {"a", "", "a"}, {"a", "\\b", "a\\b"}, {"a\\", "/b", "a\\b"},
            {"a", "C:\\b", "C:\\b"}, {"a", "\\\\pc\\s", "\\\\pc\\s"}, {"a", "..", "a\\.."}};
#else
        static const char *t[][3] = {{"/a", "b", "/a/b"}, {"/", "b", "/b"}, {"a/", "b/c", "a/b/c"}, {"", "b", "b"}, {"a", "", "a"}, {"a", "/b", "/b"}, {"a/", "/b", "/b"},
            {"a", "b", "a/b"}, {"a", "..", "a/.."}};
#endif
        for (size_t i = 0; i < sizeof t / sizeof *t; i++) GIVES(ck_join(t[i][0], t[i][1]), t[i][2]);
    }
    CTEST("other endings") {
        GIVES(ck_with_ext("a.b\\c.wav", ".mp3"), "a.b\\c.mp3");
        GIVES(ck_with_ext("a.b\\c", ".mp3"), "a.b\\c.mp3");
        GIVES(ck_with_ext("c.tar.gz", ""), "c.tar");
        CHECK(ck_has_ext("x.JPG", ".jpg .png") && ck_has_ext("x.png", "  .jpg   .PNG ") && ck_has_ext("x.gz", ".gz"));
        CHECK(!ck_has_ext("x.jp", ".jpg .png") && !ck_has_ext("x.jpgg", ".jpg") && !ck_has_ext("x", ".jpg ") && !ck_has_ext("x.jpg", "") && !ck_has_ext(".jpg", ".jpg"));
    }
    CTEST("full paths") {
#ifdef _WIN32
        GIVES(ck_full_path("D:/a/./b/../c"), "D:\\a\\c");
        char *here = ck_full_path("."), *sub = ck_full_path("x\\y"), *want = ck_join(here, "x\\y");
        CHECK_EQ_STR(sub, want);
        free(here), free(sub), free(want);
        ck_text t = {0};
        ck_add(&t, "D:\\long");
        while (t.len < 2000) ck_add(&t, "\\folder");
        GIVES(ck_full_path(t.p), t.p);
        ck_text_free(&t);
        for (int n = 505; n < 520; n++) { /* around the first guess at the room it needs */
            char p[600];
            memset(p, 'x', sizeof p), memcpy(p, "D:\\", 3), p[n] = 0;
            for (int i = 100; i < n - 1; i += 100) p[i] = '\\';
            GIVES(ck_full_path(p), p);
        }
#else
        GIVES(ck_full_path("/a/./b/../c"), "/a/c");
        GIVES(ck_full_path("/a/../../b"), "/b");
        char *here = ck_full_path("."), *sub = ck_full_path("x/y"), *want = ck_join(here, "x/y");
        CHECK_EQ_STR(sub, want);
        free(here), free(sub), free(want);
        ck_text t = {0};
        ck_add(&t, "/long");
        while (t.len < 2000) ck_add(&t, "/folder");
        GIVES(ck_full_path(t.p), t.p);
        ck_text_free(&t);
#endif
        CHECK(!ck_full_path("") && ck_error()[0]);
    }
}

CTEST_SUITE("comparing") {
    CTEST("capitals make no difference") {
        CHECK(ck_compare_nocase("Song", "sONG") == 0 && ck_compare_nocase("a", "B") < 0 && ck_compare_nocase("b", "A") > 0);
        CHECK(ck_compare_nocase("a", "ab") < 0 && ck_compare_nocase("ab", "a") > 0 && ck_compare_nocase("", "") == 0);
        CHECK(ck_compare_nocase("a/b", "a\\b") != 0 && !ck_same_path("a/b", "a/c"));
        CHECK(ck_compare_nocase("x\xC3\xA9", "X\xC3\x89") == 0); /* é É */
        CHECK(ck_compare_nocase("\xD0\x96" "a", "\xD0\xB6" "A") == 0); /* Ж ж */
#ifdef _WIN32
        CHECK(ck_same_path("D:/A/b", "d:\\a\\B"));
        CHECK(ck_same_path("\xD0\x96/a", "\xD0\xB6\\A"));        /* Ж ж */
        CHECK(ck_same_path("A\\\xC3\x89\\B", "a/\xC3\xA9/b"));
        CHECK(ck_same_path("a/\xC3\xA9/b", "A\\\xC3\x89\\B") && !ck_same_path("\xC3\xA9", "e"));
#else
        CHECK(ck_same_path("/a/b", "/a\\b") && !ck_same_path("/a/b", "/a/B") && !ck_same_path("\xC3\xA9", "e"));
#endif
    }
#ifdef _WIN32
    CTEST("the same as Windows for every letter, and one order") {
        int wrong = 0;
        for (uint32_t c = 1; c < 0x3000; c++) {
            if (c >= 0xD800 && c < 0xE000) continue;
            char a[8] = "a", b[8] = "A";
            a[1 + ck_utf8_put(c, a + 1)] = 0;
            wchar_t up = (wchar_t)c, w[2] = {(wchar_t)c, 0}, v[2] = {0};
            LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, &up, 1, v, 1, NULL, NULL, 0);
            b[1 + ck_utf8_put(v[0], b + 1)] = 0;
            int want = CompareStringOrdinal(w, 1, v, 1, TRUE) - CSTR_EQUAL;
            wrong += ck_compare_nocase(a, b) != want || ck_compare_nocase(b, a) != -want;
            want = CompareStringOrdinal(w, 1, L"m", 1, TRUE) - CSTR_EQUAL;
            wrong += ck_compare_nocase(a, "am") != want;
        }
        CHECK_EQ_INT(wrong, 0);
    }
#endif
}

/* where it is found, or -1 */
static int found(const char *s, const char *what) {
    const char *p = ck_find_nocase(s, what);
    return p ? (int)(p - s) : -1;
}

CTEST_SUITE("searching and small letters") {
    CTEST("finding") {
        static const struct { const char *s, *what; int at; } t[] = {
            {"Ab EX-99.htm", "ex-99", 3}, {"aab", "AB", 1}, {"ab", "abc", -1}, {"", "a", -1}, {"", "", 0}, {"x", "", 0}, {"abc", "C", 2}, {"a[", "A{", -1}, {"a@", "a`", -1},
            {"\xC3\xA9t\xC3\xA9", "T", 2}, {"caf\xC3\xA9", "F\xC3\x89", 2}, {"cafe", "\xC3\x89", -1}, {ODD " \xD0\x96x", "\xD0\xB6X", 12}, {ODD, "\xF0\x9F\x98\x80", 7}, {"\xC3\xA9", "e", -1},
            {"\xFF\xC3\x89", "\xC3\xA9", 1}};
        for (size_t i = 0; i < sizeof t / sizeof *t; i++) CHECK_EQ_INT(found(t[i].s, t[i].what), t[i].at);
    }
#ifdef _WIN32
    CTEST("the same as comparing, for every letter") {
        int wrong = 0;
        for (uint32_t c = 1; c < 0x10000; c++) {
            if (c >= 0xD800 && c < 0xE000) continue;
            char s[8] = {0}, up[8] = {0};
            s[ck_utf8_put(c, s)] = 0;
            wchar_t w = (wchar_t)c, u = 0;
            LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, &w, 1, &u, 1, NULL, NULL, 0);
            up[ck_utf8_put(u, up)] = 0;
            wrong += (found(s, up) == 0) != (ck_compare_nocase(s, up) == 0);
            if (c >= 0x80) /* no other letter is a plain one */
                for (char a[2] = "A"; a[0] <= 'Z'; a[0]++) wrong += found(s, a) >= 0 || found(a, s) >= 0 || CompareStringOrdinal(&w, 1, (wchar_t[]){(wchar_t)a[0]}, 1, TRUE) == CSTR_EQUAL;
        }
        CHECK_EQ_INT(wrong, 0);
    }
#endif
    CTEST("small letters") {
        GIVES(ck_lower("ABC xyz @[`{ 09"), "abc xyz @[`{ 09");
        GIVES(ck_lower(""), "");
        GIVES(ck_lower("\xC3\x89T\xC3\x89 \xD0\x96 " ODD), "\xC3\xA9t\xC3\xA9 \xD0\xB6 " ODD);
    }
    CTEST("capitals") {
        GIVES(ck_upper("ABC xyz @[`{ 09"), "ABC XYZ @[`{ 09");
        GIVES(ck_upper(""), "");
        GIVES(ck_upper("\xC3\xA9t\xC3\xA9 \xD0\xB6 \xE3\x81\x82 \xF0\x9F\x98\x80"), "\xC3\x89T\xC3\x89 \xD0\x96 \xE3\x81\x82 \xF0\x9F\x98\x80");
    }
}

static const ck_file *named(const ck_files *f, const char *name) {
    for (size_t i = 0; i < f->n; i++)
        if (strcmp(f->v[i].name, name) == 0) return &f->v[i];
    return NULL;
}

CTEST_SUITE("folders") {
    CTEST("everything in a folder") {
#ifdef _WIN32
        const char *hidden = DIR_NAME "/hidden.txt", *hidden_name = "hidden.txt";
#else
        const char *hidden = DIR_NAME "/.hidden.txt", *hidden_name = ".hidden.txt";
#endif
        const char *odd = DIR_NAME "/" ODD ".txt";
        CHECK(ck_make_dirs(DIR_NAME "/sub") && ck_write_file(hidden, "", 0) && ck_write_file(odd, "12345", 5) && ck_write_file(DIR_NAME "/sub/below.txt", "", 0));
#ifdef _WIN32
        SetFileAttributesA(hidden, FILE_ATTRIBUTE_HIDDEN);
        static const char *spell[] = {DIR_NAME, DIR_NAME "/", DIR_NAME "\\"};
        int nspell = 3;
#else
        static const char *spell[] = {DIR_NAME, DIR_NAME "/"};
        int nspell = 2;
#endif
        ck_files f = {0};
        for (int i = 0; i < nspell; i++) { /* the same list again and again: it is replaced, not added to */
            CHECK(ck_list_folder(&f, spell[i]));
            CHECK_EQ_INT(f.n, 3);
            const ck_file *a = named(&f, hidden_name), *b = named(&f, ODD ".txt"), *c = named(&f, "sub");
            CHECK(a && b && c);
            if (!a || !b || !c) continue;
            CHECK(a->hidden && !a->is_dir && a->size == 0 && !a->is_link && !b->hidden && !b->is_dir && b->size == 5 && c->is_dir && !c->is_link && !c->hidden);
            CHECK(ck_same_path(b->path, odd) && ck_file_size(b->path) == 5 && ck_is_dir(c->path));
            CHECK(b->modified == ck_file_time(odd) && b->created > 0 && c->modified > 0);
        }
#ifdef _WIN32
        FILETIME now;
        GetSystemTimeAsFileTime(&now);
        int64_t t = (int64_t)((uint64_t)now.dwHighDateTime << 32 | now.dwLowDateTime);
#else
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        int64_t t = ((int64_t)now.tv_sec + 11644473600LL) * 10000000LL + (int64_t)(now.tv_nsec / 100);
#endif
        CHECK(llabs(t - ck_file_time(odd)) < 600000000); /* within a minute */
        CHECK(ck_remove(hidden) && ck_remove(odd) && ck_remove(DIR_NAME "/sub/below.txt"));
        CHECK(ck_list_folder(&f, DIR_NAME "/sub") && f.n == 0); /* an empty one is not a failure */
        drop_dir(DIR_NAME "/sub");
        ck_files_free(&f);
    }
    CTEST("many files, and a path past 260 characters") {
        ck_text t = {0};
        ck_add(&t, DIR_NAME);
        size_t at[9];
        for (int i = 0; i < 9; i++) at[i] = t.len, ck_addf(&t, "/%02d a folder with a long name", i);
        CHECK(ck_make_dirs(t.p));
        for (int i = 0; i < 300; i++) {
            char *p = ck_format("%s/%d", t.p, i);
            CHECK(ck_write_file(p, "x", (size_t)(i & 1)));
            free(p);
        }
        ck_files f = {0};
        CHECK(ck_list_folder(&f, t.p) && f.n == 300);
        for (size_t i = 0; i < f.n; i++) CHECK(f.v[i].size == (atoi(f.v[i].name) & 1) && ck_remove(f.v[i].path));
        CHECK(ck_list_folder(&f, t.p) && f.n == 0);
        ck_files_free(&f);
        for (int i = 8; i >= 0; i--) drop_dir(t.p), t.p[at[i]] = 0;
        ck_text_free(&t);
    }
    CTEST("failures say why and leave nothing") {
        ck_files f = {0};
        CHECK(ck_list_folder(&f, "tests") && f.n > 3);
        CHECK(!ck_list_folder(&f, DIR_NAME "/none") && ck_missing() && f.n == 0);
        CHECK_EQ_STR(ck_error(), "Can't read the folder " DIR_NAME "/none: it isn't there");
        CHECK(!ck_list_folder(&f, "tests/t_ckpath.c") && !ck_missing() && f.n == 0);
        CHECK_EQ_STR(ck_error(), "Can't read the folder tests/t_ckpath.c: it isn't a folder");
#ifdef _WIN32
        if (!getenv("CI")) CHECK(!ck_list_folder(&f, "C:\\System Volume Information") && f.n == 0); /* no rights */
#endif
        CHECK(ck_list_folder(&f, "") && f.n > 3 && named(&f, "tests")); /* the current one, with bare names as paths */
        if (named(&f, "tests")) CHECK_EQ_STR(named(&f, "tests")->path, "tests");
        ck_files_free(&f);
        CHECK(ck_file_time(DIR_NAME "/none") == -1 && ck_missing());
    }
#ifdef _WIN32
    CTEST("a junction is a link") {
        CHECK(ck_make_dirs(DIR_NAME));
        if (system("mklink /J tests\\bin\\path_tmp\\link tests >nul 2>&1") != 0) CTEST_SKIP("can't make a junction");
        ck_files f = {0};
        CHECK(ck_list_folder(&f, DIR_NAME) && f.n == 1 && f.v[0].is_dir && f.v[0].is_link);
        ck_files_free(&f);
        drop_dir(DIR_NAME "/link");
        CHECK(ck_is_file("tests/t_ckpath.c"));
    }
    CTEST("a symbolic link to a file counts as that file") {
        const char *real = DIR_NAME "/real", *link = DIR_NAME "/symlink";
        CHECK(ck_make_dirs(DIR_NAME) && ck_write_file(real, "12345", 5));
        /* 2: without administrator rights, which Windows allows in developer mode */
        if (!CreateSymbolicLinkA(link, "real", 2)) {
            ck_remove(real), drop_dir(DIR_NAME);
            printf("  skip: can't make a symbolic link\n");
            g_ctest.test_skipped = 1;
            break; /* out of this test; CTEST_SKIP alone goes on */
        }
        HANDLE h = CreateFileA(real, FILE_WRITE_ATTRIBUTES, 7, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(SetFileTime(h, NULL, NULL, &(FILETIME){0, 30000000})); /* 2009 */
        CloseHandle(h);
        CHECK(ck_is_file(link) && !ck_is_dir(link) && ck_file_size(link) == 5);
        CHECK(ck_file_time(link) == (int64_t)30000000 << 32 && ck_file_time(link) == ck_file_time(real));
        ck_files f = {0};
        CHECK(ck_list_folder(&f, DIR_NAME) && f.n == 2 && named(&f, "symlink")->is_link && !named(&f, "real")->is_link);
        ck_files_free(&f);
        CHECK(ck_remove(real) && !ck_is_file(link) && ck_file_size(link) == -1 && ck_missing() && ck_file_time(link) == -1 && ck_missing());
        CHECK(ck_remove(link)); /* the link itself, also when it leads nowhere */
        drop_dir(DIR_NAME);
    }
    CTEST("asking about a link to a folder asks the folder") {
        CHECK(ck_make_dirs(DIR_NAME "/to"));
        wchar_t *w = ck_wide(DIR_NAME "/to");
        HANDLE h = CreateFileW(w, FILE_WRITE_ATTRIBUTES, 7, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
        free(w);
        CHECK(system("mklink /J tests\\bin\\path_tmp\\link tests\\bin\\path_tmp\\to >nul 2>&1") == 0);
        CHECK(SetFileTime(h, NULL, NULL, &(FILETIME){0, 30000000})); /* 2009 */
        CloseHandle(h);
        CHECK(ck_is_dir(DIR_NAME "/link") && !ck_is_file(DIR_NAME "/link"));
        CHECK(ck_file_time(DIR_NAME "/link") == (int64_t)30000000 << 32);
        drop_dir(DIR_NAME "/to"); /* now it leads nowhere */
        CHECK(!ck_is_dir(DIR_NAME "/link") && !ck_is_file(DIR_NAME "/link") && ck_file_time(DIR_NAME "/link") == -1 && ck_missing());
        CHECK(ck_file_size(DIR_NAME "/link") == -1 && ck_missing());
        CHECK(ck_remove_tree(DIR_NAME "/link"));
        drop_dir(DIR_NAME);
    }
    CTEST("an app alias, which can't be opened to ask, is still a file") {
        char *local = ck_narrow(_wgetenv(L"LOCALAPPDATA")), *dir = ck_join(local, "Microsoft\\WindowsApps");
        ck_files f = {0};
        int seen = 0;
        if (ck_list_folder(&f, dir))
            for (size_t i = 0; i < f.n; i++)
                if (!f.v[i].is_dir && f.v[i].size == 0) {
                    seen++;
                    CHECK(ck_is_file(f.v[i].path));
                }
        if (!seen) CTEST_SKIP("there are none");
        ck_files_free(&f), free(local), free(dir);
    }
#else
    CTEST("a symbolic link to a file counts as that file") {
        const char *real = DIR_NAME "/real", *link = DIR_NAME "/symlink";
        CHECK(ck_make_dirs(DIR_NAME) && ck_write_file(real, "12345", 5));
        struct stat lst;
        if (symlink("real", link) != 0 || lstat(link, &lst) != 0 || !S_ISLNK(lst.st_mode)) {
            ck_remove(link), ck_remove(real), drop_dir(DIR_NAME);
            printf("  skip: can't make a symbolic link\n");
            g_ctest.test_skipped = 1;
            break;
        }
        CHECK(ck_is_file(link) && !ck_is_dir(link) && ck_file_size(link) == 5);
        CHECK(ck_file_time(link) == ck_file_time(real));
        ck_files f = {0};
        CHECK(ck_list_folder(&f, DIR_NAME) && f.n == 2 && named(&f, "symlink")->is_link && !named(&f, "real")->is_link);
        ck_files_free(&f);
        CHECK(ck_remove(real) && !ck_is_file(link) && ck_file_size(link) == -1 && ck_missing() && ck_file_time(link) == -1 && ck_missing());
        CHECK(ck_remove(link));
        drop_dir(DIR_NAME);
    }
    CTEST("asking about a link to a folder asks the folder") {
        CHECK(ck_make_dirs(DIR_NAME "/to"));
        struct stat lst;
        if (symlink("to", DIR_NAME "/link") != 0 || lstat(DIR_NAME "/link", &lst) != 0 || !S_ISLNK(lst.st_mode)) {
            ck_remove_tree(DIR_NAME "/link"), drop_dir(DIR_NAME "/to"), drop_dir(DIR_NAME);
            printf("  skip: can't make a symbolic link\n");
            g_ctest.test_skipped = 1;
            break;
        }
        CHECK(ck_is_dir(DIR_NAME "/link") && !ck_is_file(DIR_NAME "/link"));
        CHECK(ck_file_time(DIR_NAME "/link") == ck_file_time(DIR_NAME "/to"));
        drop_dir(DIR_NAME "/to");
        CHECK(!ck_is_dir(DIR_NAME "/link") && !ck_is_file(DIR_NAME "/link") && ck_file_time(DIR_NAME "/link") == -1 && ck_missing());
        CHECK(ck_file_size(DIR_NAME "/link") == -1 && ck_missing());
        CHECK(ck_remove_tree(DIR_NAME "/link"));
        drop_dir(DIR_NAME);
    }
#endif
    CTEST("moving") {
        const char *a = DIR_NAME "/a", *b = DIR_NAME "/" ODD;
        CHECK(ck_make_dirs(DIR_NAME) && ck_write_file(a, "a", 1) && ck_write_file(b, "bb", 2));
        CHECK(!ck_move(a, b, false) && ck_file_size(a) == 1 && ck_file_size(b) == 2);
        CHECK(ck_ends(ck_error(), ": that name is already taken"));
        CHECK(ck_move(a, b, true) && !ck_is_file(a) && ck_file_size(b) == 1);
        CHECK(!ck_move(a, b, true) && ck_missing() && ck_move(b, a, false) && ck_remove(a));
        drop_dir(DIR_NAME);
    }
}

static void put(const char *path) {
    char *dir = ck_folder(path);
    CHECK(ck_make_dirs(dir) && ck_write_file(path, "x", 1));
    free(dir);
}

#define TREE DIR_NAME "/tree"
#define KEEP DIR_NAME "/keep"

CTEST_SUITE("deleting") {
    CTEST("only an empty folder") {
        put(TREE "/a");
        CHECK(!ck_remove_folder(TREE) && ck_ends(ck_error(), "tree: the folder isn't empty") && ck_is_file(TREE "/a"));
        CHECK(!ck_remove_folder(TREE "/a") && ck_is_file(TREE "/a"));
        CHECK(ck_remove(TREE "/a") && ck_remove_folder(TREE) && !ck_is_dir(TREE));
        CHECK(!ck_remove_folder(TREE) && ck_missing());
    }
    CTEST("a folder and everything in it") {
        put(TREE "/a"), put(TREE "/b/c/d.txt"), put(TREE "/" ODD "/" ODD), put(TREE "/ro"), put(TREE "/hid"), put(KEEP "/k");
#ifdef _WIN32
        SetFileAttributesA(TREE "/ro", FILE_ATTRIBUTE_READONLY);
        SetFileAttributesA(TREE "/b", FILE_ATTRIBUTE_READONLY);
        SetFileAttributesA(TREE "/hid", FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_SYSTEM);
#else
        chmod(TREE "/ro", 0444);
        chmod(TREE "/b", 0555);
#endif
        CHECK(ck_remove_tree(TREE "/") && !ck_is_dir(TREE) && ck_is_file(KEEP "/k"));
        CHECK(ck_remove_tree(TREE) && ck_remove_tree(TREE "/no/such")); /* gone is gone */
        ck_text t = {0};
        ck_add(&t, TREE);
#ifdef __APPLE__
        for (int i = 0; i < 20; i++) ck_addf(&t, "/%02d a folder with a long name", i); /* ~600 characters (macOS PATH_MAX is 1024) */
#else
        for (int i = 0; i < 40; i++) ck_addf(&t, "/%02d a folder with a long name", i); /* 1200 characters */
#endif
        ck_add(&t, "/f");
        put(t.p);
        for (int i = 0; i < 3000; i++) {
            t.len = strlen(TREE), t.p[t.len] = 0, ck_addf(&t, "/%d", i);
            CHECK(ck_write_file(t.p, "", 0));
        }
        CHECK(ck_remove_tree(TREE) && !ck_is_dir(TREE));
        ck_text_free(&t);
    }
#ifdef _WIN32
    CTEST("names that only look like the folder above") {
        put(KEEP "/k"), put(TREE "/in/x");
        char *all = ck_full_path(TREE "/in");
        static const char *odd[] = {".. ", "...", "k.", "nul"};
        for (int i = 0; i < 4; i++) {
            char *p = ck_format("\\\\?\\%s\\%s", all, odd[i]);
            wchar_t *w = ck_wide(p);
            CHECK(CreateDirectoryW(w, NULL));
            free(w), free(p);
        }
        free(all);
        put(TREE "/beside");
        CHECK(ck_remove_tree(TREE "/in") && !ck_is_dir(TREE "/in") && ck_is_file(TREE "/beside") && ck_is_file(KEEP "/k"));
        CHECK(ck_remove_tree(TREE));
    }
    CTEST("links are removed, not followed") {
        put(KEEP "/k"), put(TREE "/a");
        if (system("mklink /J tests\\bin\\path_tmp\\tree\\link tests\\bin\\path_tmp\\keep >nul 2>&1") != 0) CTEST_SKIP("can't make a junction");
        CHECK(ck_is_file(TREE "/link/k") && ck_remove_tree(TREE) && !ck_is_dir(TREE) && ck_is_file(KEEP "/k"));
        static const char *end[] = {"", "/", "\\"};
        for (int i = 0; i < 3; i++) { /* the link itself */
            char *p = ck_format(DIR_NAME "/link%s", end[i]);
            CHECK(system("mklink /J tests\\bin\\path_tmp\\link tests\\bin\\path_tmp\\keep >nul 2>&1") == 0);
            CHECK(ck_remove_tree(p) && !ck_is_dir(DIR_NAME "/link") && ck_is_file(KEEP "/k"));
            free(p);
        }
    }
    CTEST("what can't be deleted is named, and the rest goes") {
        put(TREE "/a/1"), put(TREE "/a/held"), put(TREE "/z/2");
        HANDLE h = CreateFileA(TREE "/a/held", GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(!ck_remove_tree(TREE) && !ck_missing());
        char *all = ck_full_path(TREE "/a/held"), *want = ck_format("Can't delete %s: ", all);
        CHECK(ck_starts(ck_error(), want) && !strstr(ck_error(), "empty"));
        CHECK(ck_is_file(TREE "/a/held") && !ck_is_file(TREE "/a/1") && !ck_is_dir(TREE "/z"));
        CloseHandle(h);
        CHECK(ck_remove_tree(TREE));
        free(all), free(want);
    }
    CTEST("what it refuses") {
        put(KEEP "/k");
        /* Q:, a drive that isn't there, so that a mistake here costs nothing */
        static const char *no[] = {"", "Q:\\", "Q:", "Q:/", "Q:\\a\\..", "\\\\no.invalid\\share", "\\\\?\\Q:\\"};
        bool q = GetLogicalDrives() >> ('Q' - 'A') & 1;
        if (q) CTEST_SKIP("there is a drive Q:");
        for (size_t i = 0; !q && i < sizeof no / sizeof *no; i++) CHECK(!ck_remove_tree(no[i]) && ck_starts(ck_error(), "Won't delete"));
        /* "C:" alone means the folder we are in on C: */
        char *old = ck_full_path("."), *in = ck_full_path(KEEP), only[3] = {in[0], ':', 0};
        wchar_t *w_old = ck_wide(old), *w_in = ck_wide(in);
        if (SetCurrentDirectoryW(w_in)) {
            CHECK(!ck_remove_tree(only) && ck_starts(ck_error(), "Won't delete") && ck_is_file("k"));
            CHECK(SetCurrentDirectoryW(w_old));
        }
        free(old), free(in), free(w_old), free(w_in);
        put(KEEP "/k");
        CHECK(!ck_remove_tree(KEEP "/k") && ck_ends(ck_error(), ": it isn't a folder") && ck_is_file(KEEP "/k"));
        CHECK(!ck_remove_tree(KEEP "/*") && ck_is_file(KEEP "/k"));
        CHECK(ck_remove_tree(KEEP));
    }
#else
    CTEST("links are removed, not followed") {
        put(KEEP "/k"), put(TREE "/a");
        if (symlink("../keep", TREE "/link") != 0) {
            ck_remove_tree(TREE), ck_remove_tree(KEEP);
            printf("  skip: can't make a symbolic link\n");
            g_ctest.test_skipped = 1;
            break;
        }
        CHECK(ck_is_file(TREE "/link/k") && ck_remove_tree(TREE) && !ck_is_dir(TREE) && ck_is_file(KEEP "/k"));
        CHECK(symlink("keep", DIR_NAME "/link") == 0);
        CHECK(ck_remove_tree(DIR_NAME "/link") && !ck_is_dir(DIR_NAME "/link") && ck_is_file(KEEP "/k"));
        CHECK(ck_remove_tree(KEEP));
    }
    CTEST("what it refuses") {
        put(KEEP "/k");
        static const char *no[] = {"", "/", "/a/.."};
        for (size_t i = 0; i < sizeof no / sizeof *no; i++) CHECK(!ck_remove_tree(no[i]) && ck_starts(ck_error(), "Won't delete"));
        CHECK(!ck_remove_tree(KEEP "/k") && ck_ends(ck_error(), ": it isn't a folder") && ck_is_file(KEEP "/k"));
        CHECK(ck_remove_tree(KEEP));
    }
#endif
}

#ifdef _WIN32
/* How many things in this drive's Recycle Bin came from path. It takes them out again for good: only those, whose
   record names exactly this path. $I... is the record (8 bytes version, size, time; 4 length; the path), $R... the thing. */
static int in_bin(const char *path) {
    char *all = ck_full_path(path), *bin = ck_format("%.3s$Recycle.Bin", all);
    ck_files who = {0}, f = {0};
    int n = 0;
    if (ck_list_folder(&who, bin))
        for (size_t i = 0; i < who.n; i++)
            for (size_t k = ck_list_folder(&f, who.v[i].path) ? f.n : 0; k--;) {
                if (!ck_starts(f.v[k].name, "$I")) continue;
                size_t len;
                char *rec = ck_read_file(f.v[k].path, &len);
                if (!rec) continue;
                char *from = len > 30 ? ck_narrow((const wchar_t *)(rec + 28)) : ck_strdup("");
                if (strcmp(from, all) == 0) {
                    char *thing = ck_format("%s\\$R%s", who.v[i].path, f.v[k].name + 2);
                    n += ck_is_file(thing) || ck_is_dir(thing);
                    CHECK((ck_is_dir(thing) ? ck_remove_tree(thing) : ck_remove(thing)) && ck_remove(f.v[k].path));
                    free(thing);
                }
                free(from), free(rec);
            }
    ck_files_free(&who), ck_files_free(&f);
    free(all), free(bin);
    return n;
}

CTEST_SUITE("the Recycle Bin") {
    CTEST("a file, a folder, a link") {
        char *file = ck_format(DIR_NAME "/bin %lu " ODD ".txt", GetCurrentProcessId()), *dir = ck_format(DIR_NAME "/bin %lu", GetCurrentProcessId());
        char *in = ck_join(dir, "sub/x"), *link = ck_format("%s link", dir);
        put(file);
        CHECK(ck_recycle(file) && !ck_is_file(file));
        CHECK_EQ_INT(in_bin(file), 1);
        put(in);
        CHECK(ck_recycle(dir) && !ck_is_dir(dir));
        CHECK_EQ_INT(in_bin(dir), 1);
        put(KEEP "/k");
        char *cmd = ck_format("mklink /J \"tests\\bin\\path_tmp\\%s\" tests\\bin\\path_tmp\\keep >nul 2>&1", ck_name(link));
        CHECK(system(cmd) == 0 && ck_recycle(link) && !ck_is_dir(link) && ck_is_file(KEEP "/k"));
        in_bin(link);
        CHECK(ck_is_file(KEEP "/k"));
        free(file), free(dir), free(in), free(link), free(cmd);
    }
    CTEST("failures leave it where it is") {
        const char *p = KEEP "/held";
        CHECK(!ck_recycle(KEEP "/none") && ck_missing());
        put(p);
        HANDLE h = CreateFileA(p, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL);
        CHECK(!ck_recycle(p) && ck_is_file(p) && strcmp(ck_error(), "Can't put " KEEP "/held in the Recycle Bin: another program is using it") == 0);
        CloseHandle(h);
    }
    CTEST("where there is no bin it is not deleted") {
        put(KEEP "/k");
        char *all = ck_full_path(KEEP "/k"), *net = ck_format("\\\\localhost\\%c$%s", all[0], all + 2);
        if (!ck_is_file(net)) {
            free(all), free(net);
            CTEST_SKIP("can't reach this disk over the network");
        }
        CHECK(!ck_recycle(net) && ck_is_file(net) && strstr(ck_error(), "its drive has none"));
        free(all), free(net);
    }
    CTEST("clean up") { CHECK(ck_remove_tree(DIR_NAME)); }
}

char *ck_show_line_(const char *path); /* in ckpath.c. Nothing opens here */

CTEST_SUITE("showing in Explorer") {
    CTEST("what it starts") {
        const char *p = DIR_NAME "/a, b & " ODD "/c d.txt";
        put(p);
        char *all = ck_full_path(p), *want = ck_format("explorer.exe /select,\"%s\"", all);
        CHECK(!strchr(all, '/') && strlen(all) > 20);
        GIVES(ck_show_line_(p), want);
        CHECK(!ck_show_file(DIR_NAME "/none") && ck_missing() && strcmp(ck_error(), "Can't show " DIR_NAME "/none: it isn't there") == 0);
        CHECK(!ck_show_file(""));
        CHECK(ck_remove_tree(DIR_NAME));
        free(all), free(want);
    }
}
#else
CTEST_SUITE("the Recycle Bin and showing") {
    CTEST("recycle and show fail cleanly for missing paths") {
        put(KEEP "/k");
        CHECK(!ck_recycle(KEEP "/none") && ck_missing());
        CHECK(!ck_recycle(KEEP "/k") && ck_is_file(KEEP "/k"));
        CHECK(!ck_show_file(DIR_NAME "/none") && ck_missing());
        CHECK(!ck_show_file(""));
        CHECK(ck_remove_tree(DIR_NAME));
    }
}
#endif

CTEST_SUITE("copying a folder") {
    CTEST("with what is in it, over what is there") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME "/a/" ODD "/deep") && ck_make_dirs(DIR_NAME "/a/empty") && ck_make_dirs(DIR_NAME "/b"));
        CHECK(ck_write_file(DIR_NAME "/a/one.txt", "1", 1) && ck_write_file(DIR_NAME "/a/" ODD "/deep/two.txt", "22", 2));
        CHECK(ck_write_file(DIR_NAME "/b/one.txt", "old", 3) && ck_write_file(DIR_NAME "/b/stays.txt", "", 0));
        CHECK(ck_copy_tree(DIR_NAME "/a", DIR_NAME "/b/"));
        CHECK(ck_file_size(DIR_NAME "/b/one.txt") == 1 && ck_file_size(DIR_NAME "/b/" ODD "/deep/two.txt") == 2);
        CHECK(ck_is_dir(DIR_NAME "/b/empty") && ck_is_file(DIR_NAME "/b/stays.txt"));
#ifdef _WIN32
        CHECK(!ck_copy_tree(DIR_NAME "/a", DIR_NAME "/A/empty/x") && strstr(ck_error(), "that is inside it"));
#else
        CHECK(!ck_copy_tree(DIR_NAME "/a", DIR_NAME "/a/empty/x") && strstr(ck_error(), "that is inside it"));
#endif
        CHECK(!ck_copy_tree(DIR_NAME "/a/", DIR_NAME "/a") && ck_copy_tree(DIR_NAME "/a", DIR_NAME "/ab"));
        CHECK(!ck_copy_tree(DIR_NAME "/none", DIR_NAME "/c") && ck_error()[0]);
        CHECK(ck_remove_tree(DIR_NAME));
    }
}

CTEST_SUITE("places") {
    CTEST("the program, the settings, the temp folder") {
#ifdef _WIN32
        char *exe = ck_exe_folder(), *temp = ck_temp_folder(), *self = ck_join(exe, "t_ckpath.exe");
        CHECK(ck_is_file(self) && ck_is_dir(temp) && !ck_ends(temp, "\\"));
        free(exe), free(temp), free(self);
        SetEnvironmentVariableW(L"APPDATA", L"D:\\set\x3042");
        GIVES(ck_settings_folder("App"), "D:\\set\xE3\x81\x82\\App");
        SetEnvironmentVariableW(L"APPDATA", NULL);
        CHECK(!ck_settings_folder("App") && ck_error()[0]);
#else
        char *exe = ck_exe_folder(), *temp = ck_temp_folder();
        char *self = ck_join(exe, "t_ckpath"), *self_exe = ck_join(exe, "t_ckpath.exe");
        CHECK((ck_is_file(self) || ck_is_file(self_exe)) && ck_is_dir(temp) && (strcmp(temp, "/") == 0 || !ck_ends(temp, "/")));
        free(exe), free(temp), free(self), free(self_exe);
        const char *old_home = getenv("HOME"), *old_xdg = getenv("XDG_CONFIG_HOME");
        char *keep_home = old_home ? ck_strdup(old_home) : NULL, *keep_xdg = old_xdg ? ck_strdup(old_xdg) : NULL;
#ifdef __APPLE__
        setenv("HOME", "/tmp/home\xE3\x81\x82", 1);
        GIVES(ck_settings_folder("App"), "/tmp/home\xE3\x81\x82/Library/Application Support/App");
        unsetenv("HOME");
        CHECK(!ck_settings_folder("App") && ck_error()[0]);
#else
        setenv("XDG_CONFIG_HOME", "/tmp/xdg\xE3\x81\x82", 1);
        GIVES(ck_settings_folder("App"), "/tmp/xdg\xE3\x81\x82/App");
        unsetenv("XDG_CONFIG_HOME");
        setenv("HOME", "/tmp/home\xE3\x81\x82", 1);
        GIVES(ck_settings_folder("App"), "/tmp/home\xE3\x81\x82/.config/App");
        unsetenv("HOME");
        CHECK(!ck_settings_folder("App") && ck_error()[0]);
#endif
        if (keep_home) setenv("HOME", keep_home, 1), free(keep_home);
        else unsetenv("HOME");
        if (keep_xdg) setenv("XDG_CONFIG_HOME", keep_xdg, 1), free(keep_xdg);
        else unsetenv("XDG_CONFIG_HOME");
#endif
    }
}

CTEST_MAIN()
