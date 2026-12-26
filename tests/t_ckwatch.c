#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckwatch.h"
#include "ckpath.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>

#define DIR_NAME "tests\\bin\\watch_tmp"

/* Everything that comes within a while, as lines like "added a.txt" and "moved a.txt -> b.txt" (below the folder). */
static char *all(ck_watch *w, double seconds) {
    ck_text t = {0};
    ck_reserve(&t, 0);
    ck_change c;
    static const char *const names[] = {"", "added", "changed", "removed", "moved", "lost"};
    size_t skip = strlen(DIR_NAME) + 1;
    while (ck_watch_next(w, &c, seconds)) {
        if (c.kind == CK_WATCH_LOST) ck_add(&t, "lost\n");
        else if (c.kind == CK_MOVED) ck_addf(&t, "moved %s -> %s%s\n", c.from + skip, c.path + skip, c.folder ? " (folder)" : "");
        else ck_addf(&t, "%s %s%s\n", names[c.kind], c.path + skip, c.folder ? " (folder)" : "");
        seconds = 0.4; /* once something came: until it is quiet */
    }
    return ck_take(&t);
}
#define SEES(w, want)              \
    do {                           \
        char *got_ = all(w, 3);    \
        CHECK_EQ_STR(got_, want);  \
        free(got_);                \
    } while (0)

CTEST_SUITE("watching a folder") {
    CTEST("what can't be watched says so") {
        CHECK(!ck_watch_open(DIR_NAME "\\no such folder", NULL) && ck_starts(ck_error(), "Can't watch " DIR_NAME "\\no such folder: "));
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME) && ck_write_file(DIR_NAME "\\file.txt", "x", 1));
        CHECK(!ck_watch_open(DIR_NAME "\\file.txt", NULL) && ck_error()[0]);
        ck_watch_close(NULL);
    }
    CTEST("added, changed, removed, moved") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME "\\sub") && ck_write_file(DIR_NAME "\\old.txt", "1", 1));
        ck_watch *w = ck_watch_open(DIR_NAME "\\", NULL); /* a \ at the end does no harm */
        CHECK(w && ck_watch_ok(w));
        if (!w) return;
        ck_change c;
        double t0 = ck_seconds();
        CHECK(!ck_watch_next(w, &c, 0) && ck_seconds() - t0 < 0.05);    /* nothing yet, and no waiting */
        t0 = ck_seconds();
        CHECK(!ck_watch_next(w, &c, 0.2) && ck_seconds() - t0 >= 0.19); /* waits as long as asked */
        CHECK(ck_write_file(DIR_NAME "\\new.txt", "hello", 5));
        SEES(w, "added new.txt\n");
        CHECK(ck_write_file(DIR_NAME "\\old.txt", "22", 2));
        SEES(w, "changed old.txt\n");
        CHECK(ck_remove(DIR_NAME "\\old.txt"));
        SEES(w, "removed old.txt\n");
        CHECK(ck_move(DIR_NAME "\\new.txt", DIR_NAME "\\named.txt", false));
        CHECK(ck_watch_next(w, &c, 3) && c.kind == CK_MOVED && !c.folder);
        CHECK_EQ_STR(c.path, DIR_NAME "\\named.txt");
        CHECK_EQ_STR(c.from, DIR_NAME "\\new.txt");
        CHECK(ck_make_dirs(DIR_NAME "\\made"));
        SEES(w, "added made (folder)\n");
        CHECK(ck_write_file(DIR_NAME "\\sub\\inside.txt", "x", 1)); /* not deep: only that the folder was touched, if at all */
        char *got = all(w, 0.6);
        CHECK(!strstr(got, "inside.txt"));
        free(got);
        CHECK(ck_write_file(DIR_NAME "\\caf\xc3\xa9 \xe6\x97\xa5.txt", "x", 1));
        SEES(w, "added caf\xc3\xa9 \xe6\x97\xa5.txt\n");
        ck_watch_close(w);
    }
    CTEST("a save in several steps is one change") {
        ck_watch *w = ck_watch_open(DIR_NAME, NULL);
        CHECK(w != NULL);
        if (!w) return;
        CHECK(ck_write_file(DIR_NAME "\\doc.txt", "first", 5));
        SEES(w, "added doc.txt\n");
        for (int i = 0; i < 20; i++) CHECK(ck_write_file(DIR_NAME "\\doc.txt", "again and again", (size_t)i + 1)); /* written in pieces */
        SEES(w, "changed doc.txt\n");
        CHECK(ck_replace_file(DIR_NAME "\\doc.txt", "safely", 6)); /* a temporary file, swapped in */
        SEES(w, "changed doc.txt\n");
        CHECK(ck_write_file(DIR_NAME "\\passing.tmp", "x", 1) && ck_remove(DIR_NAME "\\passing.tmp")); /* came and went */
        char *got = all(w, 0.6);
        CHECK_EQ_STR(got, "");
        free(got);
        CHECK(ck_write_file(DIR_NAME "\\fresh.txt", "x", 1) && ck_write_file(DIR_NAME "\\fresh.txt", "xy", 2));
        SEES(w, "added fresh.txt\n"); /* new and written to: still just new */
        CHECK(ck_remove(DIR_NAME "\\fresh.txt") && ck_write_file(DIR_NAME "\\fresh.txt", "other", 5));
        SEES(w, "changed fresh.txt\n"); /* removed and another put there */
        CHECK(ck_write_file(DIR_NAME "\\fresh.txt", "more", 4) && ck_remove(DIR_NAME "\\fresh.txt"));
        SEES(w, "removed fresh.txt\n");
        ck_watch_close(w);

        w = ck_watch_open(DIR_NAME, &(ck_watch_how){.settle = -1}); /* told at once, as it comes */
        CHECK(w != NULL);
        if (!w) return;
        CHECK(ck_write_file(DIR_NAME "\\now.txt", "x", 1));
        ck_change c;
        double t0 = ck_seconds();
        CHECK(ck_watch_next(w, &c, 3) && c.kind == CK_ADDED && ck_seconds() - t0 < 0.2);
        ck_watch_close(w);
    }
    CTEST("deep: what is in folders inside, and folders that move") {
        ck_watch *w = ck_watch_open(DIR_NAME, &(ck_watch_how){.deep = true});
        CHECK(w != NULL);
        if (!w) return;
        CHECK(ck_make_dirs(DIR_NAME "\\a\\b\\c"));
        char *got = all(w, 3);
        CHECK(strstr(got, "added a (folder)\n") != NULL);
        free(got);
        CHECK(ck_write_file(DIR_NAME "\\a\\b\\c\\deep.txt", "x", 1));
        got = all(w, 3);
        CHECK(strstr(got, "added a\\b\\c\\deep.txt\n") != NULL);
        free(got);
        CHECK(ck_move(DIR_NAME "\\a\\b", DIR_NAME "\\a\\renamed", false));
        got = all(w, 3);
        CHECK(strstr(got, "moved a\\b -> a\\renamed (folder)\n") != NULL);
        free(got);
        ck_watch_close(w);
    }
    CTEST("more at once than can be told, and a folder that goes away") {
        ck_watch *w = ck_watch_open(DIR_NAME, &(ck_watch_how){.settle = -1});
        CHECK(w != NULL);
        if (!w) return;
        CHECK(ck_make_dirs(DIR_NAME "\\many"));
        ck_change c;
        while (ck_watch_next(w, &c, 0.3)) {}
        ck_watch_close(w);
        w = ck_watch_open(DIR_NAME "\\many", NULL);
        CHECK(w != NULL);
        if (!w) return;
        char name[200];
        for (int i = 0; i < 6000; i++) { /* long names, never read in between: more than 64 KB of notes */
            snprintf(name, sizeof name, DIR_NAME "\\many\\a file with quite a long name so that the notes fill up %05d.txt", i);
            ck_write_file(name, "", 0);
        }
        bool lost = false;
        int told = 0;
        while (ck_watch_next(w, &c, 0.6)) lost |= c.kind == CK_WATCH_LOST, told++;
        CHECK(lost);
        CHECK(told < 6000 && ck_watch_ok(w));
        CHECK(ck_write_file(DIR_NAME "\\many\\after.txt", "x", 1)); /* and it goes on */
        CHECK(ck_watch_next(w, &c, 3) && c.kind == CK_ADDED && ck_ends(c.path, "after.txt"));
        ck_watch_close(w);

        CHECK(ck_make_dirs(DIR_NAME "\\going"));
        w = ck_watch_open(DIR_NAME "\\going", NULL);
        CHECK(w != NULL);
        if (!w) return;
        CHECK(ck_remove_folder(DIR_NAME "\\going"));
        CHECK(ck_watch_next(w, &c, 3) && c.kind == CK_WATCH_LOST && !c.path[0] && !c.from[0]);
        CHECK(!ck_watch_ok(w));
        double t0 = ck_seconds();
        CHECK(!ck_watch_next(w, &c, 5) && ck_seconds() - t0 < 1); /* nothing more will come: no waiting for it */
        ck_watch_close(w);
        ck_remove_tree(DIR_NAME);
    }
}
CTEST_MAIN()
