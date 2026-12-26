#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckcache.h"
#include "ckparallel.h"
#include "ckpath.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>

#define TMP "tests/bin/cache_tmp"

static bool holds(ck_cache *c, const char *key, const char *text) {
    size_t len = 99;
    char *got = ck_cache_get(c, key, &len);
    bool same = got ? text && len == strlen(text) && !strcmp(got, text) : !text && len == 0;
    free(got);
    return same;
}
static ck_cache *shared;
static void many_at_once(void *ctx, size_t from, size_t to) {
    int *wrong = ctx;
    char key[32], text[128];
    for (size_t i = from; i < to; i++)
    for (int round = 0; round < 40; round++) {
        snprintf(key, sizeof key, "key %d", (int)((i * 7 + (size_t)round) % 12)); /* a dozen keys that everyone fights over */
        snprintf(text, sizeof text, "value of %s, value of %s", key, key);
        if (round % 3 == 0 && !ck_cache_put(shared, key, text, strlen(text))) __atomic_add_fetch(wrong, 1, __ATOMIC_RELAXED);
        size_t len;
        char *got = ck_cache_get(shared, key, &len);
        if (got && (len != strlen(text) || strcmp(got, text))) __atomic_add_fetch(wrong, 1, __ATOMIC_RELAXED); /* whole or not at all */
        free(got);
        if (round % 17 == 5) ck_cache_remove(shared, key);
    }
}

CTEST_SUITE("disk cache") {
    CTEST("put, get, remove, clear") {
        ck_remove_tree(TMP);
        ck_cache *c = ck_cache_open(TMP "/a/b", NULL);
        CHECK(c != NULL);
        if (!c) return;
        CHECK(ck_cache_count(c) == 0 && ck_cache_bytes(c) == 0);
        CHECK(holds(c, "one", NULL) && !ck_cache_has(c, "one") && ck_cache_age(c, "one") == -1 && !ck_cache_path(c, "one"));
        CHECK(ck_cache_put(c, "one", "first", 5) && holds(c, "one", "first") && ck_cache_has(c, "one"));
        CHECK(ck_cache_put(c, "one", "second!", 7) && holds(c, "one", "second!")); /* put again replaces */
        CHECK(ck_cache_count(c) == 1 && ck_cache_bytes(c) == 7);
        CHECK(ck_cache_put(c, "", "empty key", 9) && holds(c, "", "empty key"));
        CHECK(ck_cache_put(c, "nothing in it", "", 0) && holds(c, "nothing in it", "") && ck_cache_has(c, "nothing in it"));
        char bytes[300];
        for (int i = 0; i < 300; i++) bytes[i] = (char)i;
        const char *odd = "D:\\Photos\\caf\xc3\xa9 \"x\" <1>|?*.jpg 256 1766600000\n"; /* a key is any text */
        CHECK(ck_cache_put(c, odd, bytes, 300));
        size_t len;
        char *got = ck_cache_get(c, odd, &len);
        CHECK(got && len == 300 && !memcmp(got, bytes, 300) && got[300] == 0);
        free(got);
        CHECK(holds(c, "One", NULL) && holds(c, "one ", NULL)); /* capitals and spaces count */
        CHECK(ck_cache_count(c) == 4 && ck_cache_bytes(c) == 7 + 9 + 0 + 300);
        double age = ck_cache_age(c, "one");
        CHECK(age >= 0 && age < 5);
        ck_cache_remove(c, "one"), ck_cache_remove(c, "never was");
        CHECK(holds(c, "one", NULL) && ck_cache_count(c) == 3);

        ck_cache *again = ck_cache_open(TMP "/a/b", NULL); /* another program, or the next start */
        CHECK(again && holds(again, "", "empty key") && ck_cache_count(again) == 3 && ck_cache_bytes(again) == 309);
        ck_cache_close(again);

        CHECK(ck_cache_clear(c) && ck_cache_count(c) == 0 && ck_cache_bytes(c) == 0 && holds(c, "", NULL));
        ck_files left = {0};
        CHECK(ck_list_folder(&left, TMP "/a/b") && left.n == 0); /* really empty */
        ck_files_free(&left);
        CHECK(ck_cache_put(c, "after", "x", 1) && holds(c, "after", "x"));
        ck_cache_close(c);
        ck_cache_close(NULL);
    }
    CTEST("entries as files") {
        ck_cache *c = ck_cache_open(TMP "/files", NULL);
        CHECK(c != NULL);
        if (!c) return;
        char *fresh = ck_cache_new_path(c, "big");
        CHECK(fresh != NULL && !ck_cache_keep(c, "big", fresh, -1)); /* nothing was written there */
        CHECK(ck_write_file(fresh, "made by something that writes files", 35) && !ck_cache_has(c, "big"));
        CHECK(ck_cache_keep(c, "big", fresh, -1) && holds(c, "big", "made by something that writes files"));
        CHECK(ck_file_size(fresh) == -1 && ck_cache_count(c) == 1 && ck_cache_bytes(c) == 35);
        free(fresh);
        char *path = ck_cache_path(c, "big");
        CHECK(path && ck_file_size(path) == 35);
        size_t len;
        char *text = path ? ck_read_file(path, &len) : NULL;
        CHECK(text && !strcmp(text, "made by something that writes files"));
        free(text), free(path);
        fresh = ck_cache_new_path(c, "dropped");
        CHECK(fresh && ck_write_file(fresh, "x", 1));
        ck_cache_drop(fresh);
        CHECK(ck_file_size(fresh) == -1 && !ck_cache_has(c, "dropped") && ck_cache_count(c) == 1);
        free(fresh);
        ck_cache_drop(NULL);
        ck_cache_close(c);
    }
    CTEST("entries go out of date") {
        ck_cache *c = ck_cache_open(TMP "/age", &(ck_cache_how){.max_age = 100});
        CHECK(c != NULL);
        if (!c) return;
        CHECK(ck_cache_put(c, "plain", "p", 1) && ck_cache_put_for(c, "short", "s", 1, 10) && ck_cache_put_for(c, "long", "l", 1, 1000));
        CHECK(ck_cache_put_for(c, "forever", "f", 1, 0));
        ck_cache_pretend(c, 9);
        CHECK(holds(c, "plain", "p") && holds(c, "short", "s") && ck_cache_age(c, "short") >= 9 && ck_cache_age(c, "short") < 15);
        ck_cache_pretend(c, 11);
        CHECK(holds(c, "plain", "p") && !ck_cache_has(c, "short") && holds(c, "short", NULL) && ck_cache_count(c) == 3);
        ck_cache_pretend(c, 90);
        CHECK(ck_cache_renew(c, "plain") && !ck_cache_renew(c, "short")); /* counts as put now */
        ck_cache_pretend(c, 150);
        CHECK(holds(c, "plain", "p") && holds(c, "long", "l") && ck_cache_age(c, "plain") >= 59 && ck_cache_age(c, "plain") < 65);
        ck_cache_pretend(c, 195);
        CHECK(!ck_cache_has(c, "plain") && !ck_cache_path(c, "plain") && holds(c, "long", "l"));
        ck_cache_pretend(c, 900);
        CHECK(ck_cache_renew(c, "long")); /* its own lifetime starts again */
        ck_cache_pretend(c, 1800);
        CHECK(holds(c, "long", "l"));
        ck_cache_pretend(c, 1950);
        CHECK(holds(c, "long", NULL) && holds(c, "forever", "f"));
        ck_cache_pretend(c, 3e9); /* a century on */
        CHECK(holds(c, "forever", "f") && ck_cache_count(c) == 1);

        /* tidy removes what is out of date without being asked for it, and what a crash left behind */
        ck_cache_pretend(c, 0);
        CHECK(ck_cache_put(c, "a", "1", 1) && ck_cache_put(c, "b", "2", 1));
        char *half = ck_cache_new_path(c, "crashed");
        CHECK(half && ck_write_file(half, "half", 4));
        ck_cache_tidy(c);
        CHECK(ck_cache_count(c) == 3 && ck_file_size(half) == 4); /* it may still be in the making */
        ck_cache_pretend(c, 2 * 3600);
        ck_cache_tidy(c);
        CHECK(ck_cache_count(c) == 1 && ck_file_size(half) == -1 && holds(c, "forever", "f"));
        free(half);
        ck_cache_close(c);
    }
    CTEST("the limit: what was used longest ago goes first") {
        ck_cache *c = ck_cache_open(TMP "/limit", &(ck_cache_how){.max_bytes = 10 * CK_KB});
        CHECK(c != NULL);
        if (!c) return;
        char block[1024], key[16];
        memset(block, 'x', sizeof block);
        for (int i = 0; i < 10; i++) { /* ten entries, a "minute" apart: exactly the limit */
            ck_cache_pretend(c, i * 100);
            snprintf(key, sizeof key, "block %d", i);
            CHECK(ck_cache_put(c, key, block, sizeof block));
        }
        CHECK(ck_cache_count(c) == 10 && ck_cache_bytes(c) == 10 * CK_KB);
        ck_cache_pretend(c, 2000);
        CHECK(ck_cache_has(c, "block 0")); /* looking is not using */
        char *used = ck_cache_get(c, "block 1", NULL);
        CHECK(used != NULL);
        free(used);
        free(ck_cache_path(c, "block 3")); /* nor is asking for the file */
        ck_cache_pretend(c, 2100);
        CHECK(ck_cache_put(c, "one more", block, sizeof block)); /* over the limit: down to nine tenths */
        CHECK(ck_cache_bytes(c) <= 9 * CK_KB && ck_cache_count(c) == 9);
        CHECK(!ck_cache_has(c, "block 0") && !ck_cache_has(c, "block 2"));
        CHECK(ck_cache_has(c, "block 1") && ck_cache_has(c, "block 3") && ck_cache_has(c, "block 4") && ck_cache_has(c, "one more"));
        CHECK(ck_cache_put(c, "huge", block, 0) && ck_cache_count(c) == 10);
        /* another program filled the folder meanwhile: seen at the next tidy */
        ck_cache *other = ck_cache_open(TMP "/limit", NULL);
        for (int i = 0; i < 20 && other; i++) {
            snprintf(key, sizeof key, "theirs %d", i);
            CHECK(ck_cache_put(other, key, block, sizeof block));
        }
        ck_cache_close(other);
        ck_cache_pretend(c, 2200);
        ck_cache_tidy(c);
        CHECK(ck_cache_bytes(c) <= 9 * CK_KB && ck_cache_count(c) <= 10 && ck_cache_count(c) >= 8);
        ck_cache_close(c);
    }
    CTEST("many threads at once: an entry is whole or not there") {
        shared = ck_cache_open(TMP "/threads", &(ck_cache_how){.max_bytes = 300});
        CHECK(shared != NULL);
        if (!shared) return;
        int wrong = 0;
        ck_parallel(64, 1, many_at_once, &wrong);
        CHECK_EQ_INT(wrong, 0);
        ck_cache_tidy(shared);
        CHECK(ck_cache_bytes(shared) <= 300);
        ck_files left = {0}; /* nothing half written stays behind */
        size_t halves = 0;
        CHECK(ck_list_folder(&left, TMP "/threads"));
        for (size_t i = 0; i < left.n; i++) {
            ck_files in = {0};
            if (left.v[i].is_dir && ck_list_folder(&in, left.v[i].path))
                for (size_t k = 0; k < in.n; k++) halves += strstr(in.v[k].name, ".new") != NULL;
            ck_files_free(&in);
        }
        CHECK_EQ_INT(halves, 0);
        ck_files_free(&left);
        ck_cache_close(shared);
        ck_remove_tree(TMP);
    }
}
CTEST_MAIN()
