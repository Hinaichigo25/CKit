#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckpath.h"
#include "ckrun.h"
#include "ckthread.h"

#include <fcntl.h>
#include <io.h>
#include <windows.h>

#define DIR_NAME "tests/bin/run_tmp"
#define ODD "\xE3\x81\x82 \xC3\xA9 \xF0\x9F\x98\x80"

/* This program is its own child: "--child <what> ..." */
static char *self;

static int child(int n, char **a) {
    const char *what = a[2];
    _setmode(0, _O_BINARY), _setmode(1, _O_BINARY), _setmode(2, _O_BINARY);
    if (strcmp(what, "args") == 0) {
        for (int i = 3; i < n; i++) printf("[%s]\n", a[i]);
    } else if (strcmp(what, "echo") == 0) { /* its input to both outputs */
        static char b[70000];
        for (size_t got; (got = fread(b, 1, sizeof b, stdin)) > 0;) fwrite(b, 1, got, stdout), fwrite(b, 1, got, stderr);
    } else if (strcmp(what, "code") == 0) {
        printf("out\n"), fprintf(stderr, "first\nthe reason\n\n");
        return atoi(a[3]);
    } else if (strcmp(what, "mixed") == 0) {
        for (int i = 0; i < 5; i++) printf("o%d ", i), fflush(stdout), fprintf(stderr, "e%d ", i), fflush(stderr);
    } else if (strcmp(what, "sleep") == 0) {
        printf("before\n"), fflush(stdout);
        Sleep(60000);
    } else if (strcmp(what, "crash") == 0) {
        volatile uintptr_t nowhere = 8;
        *(volatile int *)nowhere = 1;
    } else if (strcmp(what, "where") == 0) {
        char *s = ck_full_path(".");
        printf("%s", s), free(s);
    } else if (strcmp(what, "handles") == 0) { /* is this handle of the parent open here? */
        DWORD f;
        printf("%d", GetHandleInformation((HANDLE)(uintptr_t)strtoull(a[3], NULL, 10), &f));
    } else if (strcmp(what, "first") == 0) {
        printf("%d%d", ck_first_copy(a[3]), ck_first_copy(a[3]));
    } else if (strcmp(what, "lock") == 0) { /* gets it within a[4] seconds? "hold": and ends without giving it back */
        ck_program_lock *l = ck_program_lock_take(a[3], atof(a[4]));
        printf("%d", l != NULL);
        if (n > 5) return 0;
        ck_program_lock_give(l);
    } else if (strcmp(what, "leave") == 0) { /* starts another, that keeps our output open, and goes */
        wchar_t *w = ck_wide(a[0]), *line = ck_wide("x --child sleep");
        STARTUPINFOW si = {.cb = sizeof si};
        PROCESS_INFORMATION pi;
        if (CreateProcessW(w, line, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) printf("%lu", pi.dwProcessId);
        free(w), free(line);
    }
    return 0;
}

/* CHECK for conditions with commas in braces */
#define YES(...) CHECK((__VA_ARGS__))

#define RUN(r, how, ...) ck_run(r, (const char *[]){self, "--child", __VA_ARGS__, NULL}, how)

CTEST_SUITE("running a program") {
    CTEST("arguments arrive as they are") {
        static const char *args[] = {"", " ", "a b", "\"", "\\", "\\\\", "a\\", "a b\\", "a b\\\\", "\\\"", "a\\\"b", "a\\\\\"b c", "\"a b\"", "%PATH%", "^&|<>", "*", "\t", "--x=\"y z\"", ODD, "'a b'", "a\nb"};
        enum { N = sizeof args / sizeof *args };
        const char *all[N + 4] = {self, "--child", "args"};
        ck_text want = {0};
        for (int i = 0; i < N; i++) all[i + 3] = args[i], ck_addf(&want, "[%s]\n", args[i]);
        ck_ran r = {0};
        YES(ck_run(&r, all, NULL) && r.code == 0 && !r.err.len);
        CHECK_EQ_STR(ck_cstr(&r.out), want.p);
        YES(RUN(&r, NULL, "args", "again") && strcmp(r.out.p, "[again]\n") == 0); /* not added to the last */
        ck_text_free(&want), ck_ran_free(&r);
    }
    CTEST("much going in and out at once") {
        size_t n = 5000000;
        char *big = ck_alloc(n);
        for (size_t i = 0; i < n; i++) big[i] = (char)(i * 7 >> 3);
        ck_ran r = {0};
        YES(RUN(&r, (&(ck_run_how){.input = big, .input_len = n}), "echo"));
        YES(r.out.len == n && r.err.len == n && memcmp(r.out.p, big, n) == 0 && memcmp(r.err.p, big, n) == 0);
        YES(RUN(&r, (&(ck_run_how){.input = big, .input_len = n}), "args", "x") && r.out.len == 4); /* it reads none of it */
        YES(RUN(&r, NULL, "echo") && r.out.len == 0); /* no input ends at once */
        ck_ran_free(&r), free(big);
    }
    CTEST("both outputs together") {
        ck_ran r = {0};
        YES(RUN(&r, &(ck_run_how){.errors_in_out = true}, "mixed") && r.err.len == 0);
        CHECK_EQ_STR(ck_cstr(&r.out), "o0 e0 o1 e1 o2 e2 o3 e3 o4 e4 ");
        ck_ran_free(&r);
    }
    CTEST("failing programs") {
        ck_ran r = {0};
        YES(!RUN(&r, NULL, "code", "3") && r.code == 3 && !r.timed_out && strcmp(r.out.p, "out\n") == 0);
        char *want = ck_format("%s failed with code 3: the reason", self);
        CHECK_EQ_STR(ck_error(), want);
        free(want);
        YES(!RUN(&r, NULL, "crash") && r.started && strstr(ck_error(), "crashed (0xC0000005)"));
        YES(!RUN(&r, NULL, "code", "-1") && r.started && r.code == -1 && !r.timed_out); /* its own -1 */
        YES(!ck_run(&r, (const char *[]){"no such program", NULL}, NULL) && !r.started && r.code == -1);
        YES(RUN(&r, NULL, "args") && r.started);
        YES(!RUN(&r, &(ck_run_how){.folder = DIR_NAME "/none"}, "args") && !r.started);
        ck_ran_free(&r);
    }
    CTEST("too slow") {
        ck_ran r = {0};
        ULONGLONG t = GetTickCount64();
        YES(!RUN(&r, &(ck_run_how){.timeout_ms = 400}, "sleep") && r.started && r.timed_out && r.code == -1);
        YES(GetTickCount64() - t < 10000 && strcmp(ck_cstr(&r.out), "before\n") == 0);
        YES(strstr(ck_error(), "was stopped after 0.4 seconds: before"));
        ck_ran_free(&r);
    }
    CTEST("what it leaves behind is ended too") {
        ck_ran r = {0};
        ULONGLONG t = GetTickCount64();
        YES(RUN(&r, NULL, "leave") && GetTickCount64() - t < 10000);
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, strtoul(ck_cstr(&r.out), NULL, 10));
        YES(r.out.len && (!h || WaitForSingleObject(h, 5000) == WAIT_OBJECT_0));
        if (h) CloseHandle(h);
        ck_ran_free(&r);
    }
    CTEST("it gets no other handle") {
        SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
        HANDLE h[40]; /* many, so that one of these numbers can't be its own by chance */
        for (int i = 0; i < 40; i++) h[i] = CreateEventW(&sa, TRUE, FALSE, NULL);
        for (int i = 0; i < 4000; i++) CreateEventW(NULL, TRUE, FALSE, NULL);
        HANDLE last = CreateEventW(&sa, TRUE, FALSE, NULL);
        char n[32];
        snprintf(n, sizeof n, "%llu", (unsigned long long)(uintptr_t)last);
        ck_ran r = {0};
        YES(RUN(&r, NULL, "handles", n));
        CHECK_EQ_STR(ck_cstr(&r.out), "0");
        for (int i = 0; i < 40; i++) CloseHandle(h[i]);
        ck_ran_free(&r);
    }
    CTEST("its folder") {
        YES(ck_make_dirs(DIR_NAME "/" ODD));
        char *want = ck_full_path(DIR_NAME "/" ODD);
        ck_ran r = {0};
        YES(RUN(&r, &(ck_run_how){.folder = DIR_NAME "/" ODD}, "where"));
        CHECK_EQ_STR(ck_cstr(&r.out), want);
        YES(!RUN(&r, &(ck_run_how){.folder = DIR_NAME "/none"}, "where") && strstr(ck_error(), "/none isn't there"));
        free(want), ck_ran_free(&r);
    }
    CTEST("no handles are lost") {
        ck_ran r = {0};
        RUN(&r, NULL, "args");
        DWORD a = 0, b = 0;
        GetProcessHandleCount(GetCurrentProcess(), &a);
        for (int i = 0; i < 20; i++) RUN(&r, (&(ck_run_how){.input = "x", .input_len = 1}), "args"), ck_run(&r, (const char *[]){"no such program", NULL}, NULL);
        GetProcessHandleCount(GetCurrentProcess(), &b);
        YES(b < a + 10);
        ck_ran_free(&r);
    }
}

CTEST_SUITE("finding a program") {
    CTEST("beside this one, in PATH, never in the current folder") {
        wchar_t *old = _wcsdup(_wgetenv(L"PATH"));
        char *dir = ck_full_path(DIR_NAME "/" ODD), *there = ck_join(dir, "ck_tool.exe"), *got;
        YES(ck_make_dirs(dir) && ck_copy_file(self, there) && ck_copy_file(self, "ck_here.exe"));
        char *path = ck_format("PATH=.;relative;;\"%s\";C:\\Windows\\System32", dir);
        wchar_t *w = ck_wide(path);
        _wputenv(w);
        got = ck_find_program("ck_tool"); YES(got && ck_same_path(got, there)); free(got);
        got = ck_find_program("CK_TOOL.EXE"); YES(got && ck_same_path(got, there)); free(got);
        got = ck_find_program("t_ckrun"); YES(got && ck_same_path(got, self)); free(got);
        got = ck_find_program("./ck_here"); YES(got != NULL); free(got);
        YES(!ck_find_program("ck_here") && ck_missing() && !ck_find_program("") && !ck_find_program("./none"));
        YES(!ck_find_program("no_such") && strcmp(ck_error(), "Can't find the program no_such: it isn't there") == 0);
        ck_ran r = {0};
        /* Started from there, with gcc's folder gone from PATH, it lacks its DLLs: that must end, not wait on an unseen box. */
        YES(!ck_run(&r, (const char *[]){"ck_tool", "--child", "args", "x", NULL}, &(ck_run_how){.timeout_ms = 20000}) && !r.timed_out);
        YES(strstr(ck_error(), "ck_tool crashed (0xC0000135)"));
        const char *bat = DIR_NAME "/x.bat";
        YES(ck_write_file(bat, "@echo hi\r\n", 10) && !ck_run(&r, (const char *[]){bat, NULL}, NULL) && strstr(ck_error(), "batch file"));
        YES(ck_write_file(there, "not a program", 13) && !ck_run(&r, (const char *[]){"ck_tool", NULL}, NULL) && ck_starts(ck_error(), "Can't run ck_tool: "));
        char *longest = ck_alloc(40001);
        memset(longest, 'x', 40000), longest[40000] = 0;
        YES(!RUN(&r, NULL, longest) && strstr(ck_error(), "too long"));
        ck_remove("ck_here.exe"), ck_remove(there), ck_remove(bat);
        free(w), free(path), free(there), free(longest), ck_ran_free(&r);
        w = ck_wide(dir), RemoveDirectoryW(w), RemoveDirectoryA(DIR_NAME), free(w), free(dir);
        wchar_t *back = ck_calloc(wcslen(old) + 6, sizeof *back);
        wcscpy(back, L"PATH="), wcscat(back, old), _wputenv(back), free(back), free(old);
    }
}

static void wait_in_vain(void *ctx) {
    void **a = ctx;
    if (!ck_program_lock_take(a[0], 0.05)) ck_copy(a[1], 200, ck_error());
}
CTEST_SUITE("several programs") {
    char name[80], other[80];
    CK_FMT(name, "t_ckrun\\test %lu", GetCurrentProcessId()); /* its own name each run, so two runs at once don't meet */
    CK_FMT(other, "t_ckrun other %lu", GetCurrentProcessId());
    CTEST("the first copy is this one, every time it asks; another program is not") {
        ck_ran r = {0};
        YES(ck_first_copy(name) && ck_first_copy(name) && ck_first_copy(other));
        YES(RUN(&r, NULL, "first", name));
        CHECK_EQ_STR(ck_cstr(&r.out), "00");
        YES(RUN(&r, NULL, "first", "t_ckrun nobody asked"));
        CHECK_EQ_STR(ck_cstr(&r.out), "11");
        YES(RUN(&r, NULL, "first", "t_ckrun nobody asked")); /* that one has ended: the name is free again */
        CHECK_EQ_STR(ck_cstr(&r.out), "11");
        ck_ran_free(&r);
    }
    CTEST("a lock between programs") {
        ck_ran r = {0};
        ck_program_lock *l = ck_program_lock_take(name, 0);
        YES(l != NULL);
        double t = ck_seconds();
        YES(RUN(&r, NULL, "lock", name, "0.3"));
        CHECK_EQ_STR(ck_cstr(&r.out), "0"); /* ours */
        YES(ck_seconds() - t > 0.25);
        YES(RUN(&r, NULL, "lock", other, "0"));
        CHECK_EQ_STR(ck_cstr(&r.out), "1"); /* another name is another lock */
        ck_program_lock_give(l);
        YES(RUN(&r, NULL, "lock", name, "0"));
        CHECK_EQ_STR(ck_cstr(&r.out), "1");
        YES(RUN(&r, NULL, "lock", name, "0", "hold")); /* a program that ends with the lock gives it up */
        l = ck_program_lock_take(name, 5);
        YES(l != NULL);
        ck_program_lock_give(l), ck_program_lock_give(NULL);
        l = ck_program_lock_take(name, -1);
        YES(l != NULL);
        ck_program_lock_give(l);
        ck_ran_free(&r);
    }
    CTEST("waiting too long says for what and how long") {
        ck_program_lock *l = ck_program_lock_take(other, 0);
        char said[200] = "";
        ck_thread *t = ck_thread_start(wait_in_vain, (void *[]){other, said}, 0); /* another thread: this one would get it again */
        ck_thread_join(t);
        YES(strstr(said, other) && strstr(said, "0.05 seconds"));
        ck_program_lock_give(l);
    }
}

int main(void) {
    int n;
    char **a = ck_args(&n);
    if (n > 2 && strcmp(a[1], "--child") == 0) {
        int code = child(n, a);
        fflush(stdout);
        free(a);
        return code;
    }
    char *dir = ck_exe_folder();
    self = ck_join(dir, "t_ckrun.exe");
    free(dir);
    int code = ctest_run_all(n, a);
    free(self), free(a);
    return code;
}
