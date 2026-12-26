#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckcrash.h"
#include "cklog.h"
#include "ckpath.h"
#include "ckrun.h"
#include "ckthread.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define DIR_NAME "tests\\bin\\crash_tmp"

/* ---- the program that crashes: this same exe, started with "crash <how>" ---- */
static volatile int zero;
static int *volatile nowhere;
__attribute__((noinline)) static int deeper(int n) {
    volatile char room[4096];
    room[0] = (char)n;
    return n > 100000000 ? room[0] : deeper(n + 1) + room[0];
}
__attribute__((noinline)) static void inner(const char *how) {
    if (!strcmp(how, "null")) *nowhere = 7;
    else if (!strcmp(how, "divide")) zero = 10 / zero;
    else if (!strcmp(how, "stack")) zero = deeper(0);
    else if (!strcmp(how, "abort")) abort();
    else if (!strcmp(how, "memory")) free(ck_alloc((size_t)1 << 62));
    else if (!strcmp(how, "jump")) ((void (*)(void))(uintptr_t)0x10)();
}
__attribute__((noinline)) static void outer(const char *how) {
    inner(how);
    zero++; /* so that the call above is no jump, and outer is on the stack */
}
static void on_thread(void *ctx) { outer(ctx); }
static int crash_child(char **argv) {
    const char *how = argv[2], *folder = argv[3];
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX); /* no window from Windows while the tests run */
    ck_log_stderr(false);
    char *log = ck_join(folder, "app.log");
    ck_log_open(log);
    for (int i = 0; i < 300; i++) ck_log(CK_INFO, "line %d of the log, long enough that only the last ones fit into a report", i);
    ck_log(CK_WARN, "the last line before it happens");
    if (!ck_crash_watch(folder, &(ck_crash_how){.about = "Crasher 1.2 (caf\xc3\xa9)", .log = log, .quiet = true, .keep = 2, .no_dump = !strcmp(how, "nodump")})) return 5;
    ck_crash_note("an older note");
    ck_crash_note("reading %s, item %d", "D:\\some\\file \xe6\x97\xa5.png", 42);
    if (!strcmp(how, "none")) { /* leaves as a tidy program does */
        ck_log_close();
        free(log);
        return 0;
    }
    if (!strcmp(how, "thread")) ck_thread_join(ck_thread_start(on_thread, "null", 0));
    outer(!strcmp(how, "nodump") ? "null" : how);
    return 0; /* never */
}

/* Runs the crasher; gives back its report (caller frees) and its exit code. */
static char *crash(const char *how, int *code, bool *dump) {
    char self[1024];
    GetModuleFileNameA(NULL, self, sizeof self);
    ck_remove_tree(DIR_NAME "\\run");
    ck_make_dirs(DIR_NAME "\\run");
    ck_ran r = {0};
    ck_run(&r, (const char *[]){self, "crash", how, DIR_NAME "\\run", NULL}, &(ck_run_how){.timeout_ms = 60000});
    *code = r.code;
    ck_ran_free(&r);
    char *txt = ck_crash_newest(DIR_NAME "\\run"), *dmp = txt ? ck_with_ext(txt, ".dmp") : NULL;
    *dump = dmp && ck_file_size(dmp) > 1000;
    char *text = txt ? ck_read_file(txt, NULL) : NULL;
    free(txt), free(dmp);
    return text;
}
#define HAS(text, what) CHECK((text) && strstr((text), (what)) != NULL)

CTEST_SUITE("crash reports") {
    int code;
    bool dump;
    CTEST("a program that does not crash leaves nothing") {
        char *t = crash("none", &code, &dump);
        CHECK(!t && code == 0 && !dump);
        free(t);
        CHECK(!ck_crash_newest(DIR_NAME "\\no such folder"));
    }
    CTEST("memory that is not there: what, where, the note, the stack and the log") {
        char *t = crash("null", &code, &dump);
        CHECK(t != NULL && dump && (unsigned)code == 0xC0000005u);
        HAS(t, "Crasher 1.2 (caf\xc3\xa9)\r\nCrashed on 20");
        HAS(t, "What: used memory that is not there (code C0000005)");
        HAS(t, "it wrote to 0x0, which is what comes of using a pointer that is NULL");
        HAS(t, "Where: t_ckcrash.exe+0x");
        HAS(t, "(addr2line: 0x");
        HAS(t, "Doing: reading D:\\some\\file \xe6\x97\xa5.png, item 42");
        HAS(t, "Stack, innermost first:\r\n  t_ckcrash.exe+0x");
        HAS(t, "KERNEL32.DLL+0x"); /* down to where Windows started the program */
        HAS(t, "(addr2line: 0x14000"); /* counted from where the exe asks to be loaded, not from where it happens to be */
        HAS(t, "processors, ");
        HAS(t, "The last lines of the log:\r\n");
        HAS(t, "the last line before it happens");
        HAS(t, "line 299 of the log");
        CHECK(t && !strstr(t, "line 100 of the log") && !strstr(t, "an older note"));
        /* at least three places in this exe: inner, outer, and what called them */
        int frames = 0;
        for (const char *p = t ? strstr(t, "Stack, innermost") : NULL; p && (p = strstr(p, "\n  t_ckcrash.exe+0x")); p++) frames++;
        CHECK(frames >= 3);
        free(t);
    }
    CTEST("the other ways to die") {
        char *t = crash("divide", &code, &dump);
        HAS(t, "What: divided a whole number by zero (code C0000094)");
        CHECK(dump);
        free(t);
        t = crash("stack", &code, &dump);
        HAS(t, "What: the stack ran out");
        HAS(t, "Stack, innermost first:\r\n  t_ckcrash.exe+0x");
        CHECK(dump);
        free(t);
        t = crash("abort", &code, &dump);
        HAS(t, "What: the program ended itself (abort)");
        HAS(t, "\n  t_ckcrash.exe+0x");
        CHECK(dump && code == 3);
        free(t);
        t = crash("memory", &code, &dump); /* ck_alloc gives up when there is no memory */
        HAS(t, "What: the program ended itself (abort)");
        free(t);
        t = crash("jump", &code, &dump);
        HAS(t, "it ran what is at 0x10");
        HAS(t, "Where: 0x10  (in no file");
        HAS(t, "\n  t_ckcrash.exe+0x"); /* and from there back into the program */
        free(t);
        t = crash("thread", &code, &dump); /* on another thread than the one that began watching */
        HAS(t, "What: used memory that is not there");
        HAS(t, "\n  t_ckcrash.exe+0x");
        free(t);
        t = crash("nodump", &code, &dump);
        CHECK(t && !dump);
        free(t);
    }
    CTEST("only the newest reports are kept") {
        ck_remove_tree(DIR_NAME "\\run");
        CHECK(ck_make_dirs(DIR_NAME "\\run"));
        const char *old[] = {"crash 2020-01-01 10-00-00", "crash 2021-05-05 10-00-00", "crash 2022-03-03 10-00-00", "crash 2019-12-31 23-59-59"};
        for (int i = 0; i < 4; i++) {
            char *a = ck_format(DIR_NAME "\\run\\%s.txt", old[i]), *b = ck_format(DIR_NAME "\\run\\%s.dmp", old[i]);
            CHECK(ck_write_file(a, "old", 3) && ck_write_file(b, "old", 3));
            free(a), free(b);
        }
        CHECK(ck_write_file(DIR_NAME "\\run\\notes.txt", "mine", 4)); /* not a report: left alone */
        char *newest = ck_crash_newest(DIR_NAME "\\run");
        CHECK_EQ_STR(newest, DIR_NAME "\\run\\crash 2022-03-03 10-00-00.txt");
        free(newest);
        char self[1024];
        GetModuleFileNameA(NULL, self, sizeof self);
        ck_ran r = {0};
        CHECK(ck_run(&r, (const char *[]){self, "crash", "none", DIR_NAME "\\run", NULL}, NULL)); /* keep = 2 */
        ck_ran_free(&r);
        CHECK(!ck_is_file(DIR_NAME "\\run\\crash 2019-12-31 23-59-59.txt") && !ck_is_file(DIR_NAME "\\run\\crash 2020-01-01 10-00-00.txt"));
        CHECK(!ck_is_file(DIR_NAME "\\run\\crash 2020-01-01 10-00-00.dmp"));
        CHECK(ck_is_file(DIR_NAME "\\run\\crash 2021-05-05 10-00-00.txt") && ck_is_file(DIR_NAME "\\run\\crash 2022-03-03 10-00-00.dmp"));
        CHECK(ck_is_file(DIR_NAME "\\run\\notes.txt"));
        ck_remove_tree(DIR_NAME);
    }
}

int main(int argc, char **argv) {
    if (argc >= 4 && !strcmp(argv[1], "crash")) return crash_child(argv);
    return ctest_run_all(argc, argv);
}
