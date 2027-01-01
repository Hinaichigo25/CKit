#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#endif
#include "ctest.h"
#include "cklog.h"
#include "ckparallel.h"
#include "ckpath.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <errno.h>
#include <unistd.h>
#endif

#define DIR_NAME "tests/bin/log_tmp"
#define LOG DIR_NAME "/\xE3\x81\x82.log"

static void clean(void) {
    ck_log_close();
    ck_log_stderr(false), ck_log_level(CK_INFO);
    ck_make_dirs(DIR_NAME);
    ck_files f = {0};
    ck_list_folder(&f, DIR_NAME);
    for (size_t i = 0; i < f.n; i++) ck_remove(f.v[i].path);
    ck_files_free(&f);
}

static void many(void *ctx, size_t i) {
    (void)ctx;
    for (int k = 0; k < 500; k++) ck_log(CK_INFO, "thread %zu line %d %.*s.", i, k, (int)(k % 90), "------------------------------------------------------------------------------------------");
}

/* The lines of a log, checked one by one: time in front, in order, and ending in the dot every line here has. */
static size_t good_lines(const char *path, char last[24]) {
    char *s = ck_read_file(path, NULL);
    size_t n = 0;
    for (char *p = s, *e; p && (e = strchr(p, '\n')) != NULL; p = e + 1, n++) {
        bool ok = e - p > 30 && e[-1] == '.' && p[4] == '-' && p[10] == ' ' && p[19] == ',' && memcmp(p + 23, " INFO  ", 7) == 0 && strncmp(last, p, 23) <= 0;
        if (!ok) {
            printf("  %.*s\n", (int)(e - p), p);
            CHECK(ok);
            break;
        }
        memcpy(last, p, 23);
    }
    CHECK(s && (!*s || s[strlen(s) - 1] == '\n'));
    free(s);
    return n;
}

CTEST_SUITE("log") {
    CTEST("lines, levels, adding to an old file") {
        clean();
        ck_log(CK_ERROR, "goes nowhere");
        CHECK(ck_write_file(LOG, "old\n", 4) && ck_log_open(LOG));
#ifdef _WIN32
        ck_fail("kept"), SetLastError(1234);
        ck_log(CK_DEBUG, "hidden"), ck_log(CK_INFO, "a %d%%", 5), ck_log(CK_WARN, "%s", ""), ck_log(CK_ERROR, "\xC3\xA9 %s", "x");
        CHECK(GetLastError() == 1234 && strcmp(ck_error(), "kept") == 0);
#else
        ck_fail("kept"), errno = EINVAL;
        ck_log(CK_DEBUG, "hidden"), ck_log(CK_INFO, "a %d%%", 5), ck_log(CK_WARN, "%s", ""), ck_log(CK_ERROR, "\xC3\xA9 %s", "x");
        CHECK(errno == EINVAL && strcmp(ck_error(), "kept") == 0);
#endif
        char *s = ck_read_file(LOG, NULL); /* while it is open */
        CHECK(s && ck_starts(s, "old\n") && strlen(s) == 4 + 35 + 33 + 35);
        CHECK(s && strstr(s, " INFO  a 5%\n") && strstr(s, " WARNING \n") && strstr(s, " ERROR \xC3\xA9 x\n"));
        free(s);
        ck_log_level(CK_DEBUG), ck_log(CK_DEBUG, "shown");
        s = ck_read_file(LOG, NULL);
        CHECK(s && ck_ends(s, " DEBUG shown\n"));
        free(s);
        char *big = ck_alloc(100001);
        memset(big, 'x', 100000), big[100000] = 0;
        int64_t before = ck_file_size(LOG);
        ck_log(CK_INFO, "%s", big);
        CHECK(ck_file_size(LOG) == before + 24 + 6 + 100000 + 1);
        free(big);
        CHECK(!ck_log_open(DIR_NAME "/none/x.log") && ck_missing() && ck_starts(ck_error(), "Can't write the log "));
        clean();
    }
    CTEST("many threads: whole lines, all of them, in order, through the change of files") {
        clean();
        char *pad = ck_alloc((2 << 20) - 200000);
        memset(pad, '\n', (2 << 20) - 200000);
        CHECK(ck_write_file(LOG, pad, (2 << 20) - 200000) && ck_log_open(LOG));
        free(pad);
        ck_each(8, 8, many, NULL);
        ck_log_close();
        char *one = ck_read_file(LOG ".1", NULL), last[24] = "";
        CHECK(one != NULL && ck_file_size(LOG ".1") >= 2 << 20 && ck_file_size(LOG ".1") < (2 << 20) + 200 && !ck_is_file(LOG ".2"));
        if (one) ck_write_file(LOG ".1", one + strspn(one, "\n"), strlen(one + strspn(one, "\n")));
        free(one);
        size_t n = good_lines(LOG ".1", last);
        CHECK_EQ_INT(n + good_lines(LOG, last), 4000);
        clean();
    }
    CTEST("three old files are kept") {
        clean();
        char *line = ck_alloc(1 << 20);
        memset(line, 'x', (1 << 20) - 1), line[(1 << 20) - 1] = 0;
        CHECK(ck_log_open(LOG));
        for (int i = 0; i < 12; i++) ck_log(CK_INFO, "%d%s", i, line); /* two fill a file */
        ck_files f = {0};
        CHECK(ck_list_folder(&f, DIR_NAME) && f.n == 4);
        ck_files_free(&f);
        static const struct { const char *path, *starts; } want[] = {{LOG ".1", "10x"}, {LOG ".2", "8x"}, {LOG ".3", "6x"}};
        for (int i = 0; i < 3; i++) {
            char *s = ck_read_file(want[i].path, NULL);
            CHECK(s && ck_starts(s + 30, want[i].starts));
            free(s);
        }
        CHECK(ck_file_size(LOG) == 0);
        free(line);
        clean();
    }
#ifdef _WIN32
    CTEST("a viewer that forbids renaming") {
        clean();
        char *pad = ck_calloc(2 << 20, 1);
        CHECK(ck_write_file(LOG, pad, 2 << 20) && ck_log_open(LOG));
        wchar_t *w = ck_wide_path(LOG);
        HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        SetLastError(1234);
        ck_log(CK_INFO, "one"); /* changing files fails here and there, which the caller must not see */
        CHECK(GetLastError() == 1234);
        ck_log(CK_INFO, "two");
        CHECK(ck_file_size(LOG) == 34 && ck_file_size(LOG ".1") == (2 << 20) + 34);
        CloseHandle(h), free(w), free(pad);
        clean();
        RemoveDirectoryA(DIR_NAME);
    }
#else
    CTEST("clean up") {
        clean();
        rmdir(DIR_NAME);
    }
#endif
}

CTEST_MAIN()
