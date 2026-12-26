#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckpath.h"
#include "ckrun.h"

#ifdef CKIT_CHECK_MEMORY

static ck_ran r;

static int count(const char *s, const char *what) {
    int n = 0;
    for (; (s = strstr(s, what)) != NULL; s++) n++;
    return n;
}

/* Runs the program that makes the mistake, and wants these words in this order, the first at the very start. */
static void expect(const char *mistake, int code, const char *const *words) {
    char *dir = ck_exe_folder(), *exe = ck_join(dir, "memory_mistakes.exe");
    ck_run(&r, (const char *[]){exe, mistake, NULL}, &(ck_run_how){.timeout_ms = 60000});
    CHECK_EQ_INT(r.code, code);
    size_t n = 0;
    for (size_t i = 0; i < r.err.len; i++)
        if (r.err.p[i] != '\r') r.err.p[n++] = r.err.p[i];
    if (r.err.p) r.err.p[r.err.len = n] = 0;
    const char *at = ck_cstr(&r.err);
    bool ok = words[0] ? ck_starts(at, words[0]) : !r.err.len;
    for (; ok && *words; words++) {
        at = strstr(at, *words);
        ok = at != NULL;
        if (ok) at += strlen(*words);
        else printf("  no \"%s\"\n", *words);
    }
    CHECK(ok);
    if (!ok) printf("%s\n", ck_cstr(&r.err));
    free(dir), free(exe);
}
#define EXPECT(mistake, code, ...) expect(mistake, code, (const char *[]){__VA_ARGS__ __VA_OPT__(,) NULL})
#define MADE "make_piece (memory_mistakes.c:"
#define FREED "let_go (memory_mistakes.c:"
#define MAIN "main (memory_mistakes.c:"

CTEST_SUITE("memory check") {
    CTEST("a program without mistakes") { EXPECT("fine", 0); }
    CTEST("never freed") {
        EXPECT("lost", 86, "memory: 3 pieces never freed, 72 bytes, made in\n", MADE, MAIN, "never freed: 3 in all");
        EXPECT("lost list", 86, "memory: 1 piece never freed, 16 bytes, made in\n", "ck_alloc (base.c:", "make_list (memory_mistakes.c:", MAIN, "never freed: 8 in all");
        EXPECT("lost ring", 86, "memory: ", "never freed: 4 in all");
    }
    CTEST("freed twice") {
        EXPECT("twice", 86, "memory: a piece of 30 bytes was freed twice\n", "again in", FREED, MAIN, "first in", FREED, MAIN, "made in", MADE, MAIN, "other mistakes: 1");
        CHECK(!strstr(ck_cstr(&r.err), "never freed"));
    }
    CTEST("written where it shouldn't be") {
        EXPECT("past", 86, "memory: a piece of 30 bytes was written past its end\n", "made in", MADE, MAIN, "noticed when it was freed in", FREED, MAIN, "other mistakes: 1");
        EXPECT("past and kept", 86, "memory: a piece of 30 bytes was written past its end\n", "made in", MADE, MAIN, "other mistakes: 1");
        EXPECT("before", 86, "memory: a piece of 30 bytes was written before its start\n", "made in", MADE, MAIN, "other mistakes: 1");
        EXPECT("late", 86, "memory: a piece of 30 bytes was written to after it was freed\n", "made in", MADE, MAIN, "freed in", FREED, MAIN, "other mistakes: 1");
        EXPECT("late, long ago", 86, "memory: a piece of 30 bytes was written to after it was freed\n", "made in", MADE, MAIN, "freed in", FREED, MAIN, "other mistakes: 1");
        EXPECT("arena", 86, "memory: a piece of 21 bytes was written past its end\n", "ck_arena_more (base.c:", MAIN, "other mistakes: 1");
        EXPECT("old after realloc", 86, "memory: a piece of 30 bytes was written to after it was freed\n", "other mistakes: 1");
    }
    CTEST("freeing what malloc didn't give") {
        EXPECT("inside", 86, "memory: a piece of 30 bytes was freed by a pointer to somewhere inside it\n", "in\n", FREED, MAIN, "made in", MADE, MAIN);
        EXPECT("wild", 86, "memory: something was freed that malloc did not give out", FREED, MAIN);
    }
    CTEST("new memory is not zero by luck, and reports have an end") {
        EXPECT("new is not zero", 86, "memory: 1 piece never freed, 8 bytes");
        EXPECT("many", 86, "memory: a piece", "more mistakes are only counted", "other mistakes: 50");
        CHECK_EQ_INT(count(r.err.p, "was freed twice"), 20);
    }
    CTEST("done") { ck_ran_free(&r); }
}

#else

CTEST_SUITE("memory check") {
    CTEST("only with -Mode memory") { CTEST_SKIP("the check is not in this build"); }
}

#endif

CTEST_MAIN()
