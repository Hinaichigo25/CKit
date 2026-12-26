#include "ctest.h"
#include "ckmap.h"

#include <windows.h>
#include <psapi.h>

static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; }

CTEST_SUITE("map") {
    CTEST("empty") {
        ck_map m = {0};
        size_t at = 0;
        CHECK(!ck_map_find(&m, "a") && !ck_map_remove(&m, "a") && !ck_map_next(&m, &at, NULL, NULL) && m.n == 0);
        ck_map_clear(&m), ck_map_free(&m), ck_map_free(&m);
    }
    CTEST("add, find, count, set") {
        ck_map m = {0};
        for (int i = 0; i < 5; i++) ++*ck_map_add(&m, "five");
        ck_map_set(&m, "", -1), ck_map_set(&m, "big", INT64_MIN), ck_map_set(&m, "big", INT64_MAX);
        CHECK(*ck_map_find(&m, "five") == 5 && *ck_map_find(&m, "") == -1 && *ck_map_find(&m, "big") == INT64_MAX);
        CHECK(!ck_map_find(&m, "fiv") && !ck_map_find(&m, "fives") && m.n == 3);
        char key[8] = "mine";
        ck_map_set(&m, key, 1), key[0] = 'x';
        CHECK(ck_map_find(&m, "mine") && !ck_map_find(&m, "xine"));
        ck_map_free(&m);
    }
    CTEST("every key length up to 100") {
        ck_map m = {0};
        char k[101];
        for (int n = 0; n <= 100; n++)
            for (int last = 'a'; last < 'e'; last++) memset(k, 'a', 100), k[n] = 0, n ? (void)(k[n - 1] = (char)last) : (void)0, ck_map_set(&m, k, n * 10 + last);
        int wrong = 0;
        for (int n = 1; n <= 100; n++)
            for (int last = 'a'; last < 'e'; last++) {
                memset(k, 'a', 100), k[n] = 0, k[n - 1] = (char)last;
                int64_t *v = ck_map_find(&m, k);
                wrong += !v || *v != n * 10 + last;
            }
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(m.n, 401);
        ck_map_free(&m);
    }
    CTEST("the order they were added in, also after removing") {
        ck_map m = {0};
        char k[16];
        for (int i = 0; i < 1000; i++) sprintf(k, "k%d", i), ck_map_set(&m, k, i);
        for (int i = 0; i < 1000; i += 3) {
            sprintf(k, "k%d", i);
            CHECK(ck_map_remove(&m, k));
        }
        CHECK(!ck_map_remove(&m, "k0") && !ck_map_find(&m, "k0") && m.n == 666);
        ck_map_set(&m, "k0", 5000);
        for (int i = 1000; i < 3000; i++) sprintf(k, "k%d", i), ck_map_set(&m, k, i); /* grows */
        size_t at = 0, seen = 0;
        const char *key;
        int64_t v, want = 0;
        int wrong = 0;
        while (ck_map_next(&m, &at, &key, &v)) {
            do want++;
            while (want < 1000 && want % 3 == 0);
            if (seen++ == 666) wrong += strcmp(key, "k0") || v != 5000, want = 999;
            else sprintf(k, "k%d", (int)want), wrong += strcmp(key, k) || v != want;
        }
        CHECK_EQ_INT(wrong, 0);
        CHECK_EQ_INT(seen, 2667);
        ck_map_free(&m);
    }
    CTEST("random changes against a plain array") {
        enum { KEYS = 700 };
        static int64_t value[KEYS];
        static bool there[KEYS];
        ck_map m = {0};
        size_t n = 0, wrong = 0;
        char k[40];
        for (int step = 0; step < 600000; step++) {
            uint64_t r = rnd();
            int i = (int)(r % KEYS), grow = step / 50000 % 2; /* waves of adding and removing */
            sprintf(k, i & 1 ? "%d" : "a longer key, over eight bytes %d", i);
            int64_t *f = ck_map_find(&m, k);
            wrong += (f != NULL) != there[i] || (f && *f != value[i]);
            if ((r >> 32) % 10 < (grow ? 7 : 3)) n += !there[i], there[i] = true, value[i] = step, ck_map_set(&m, k, step);
            else wrong += ck_map_remove(&m, k) != there[i], n -= there[i], there[i] = false;
            wrong += m.n != n;
            if (step % 99991 == 0) ck_map_clear(&m), memset(there, 0, sizeof there), n = 0;
            if (step % 5000 == 0) {
                size_t at = 0, seen = 0;
                int64_t v;
                while (ck_map_next(&m, &at, NULL, &v)) seen++;
                wrong += seen != n;
            }
        }
        CHECK_EQ_INT(wrong, 0);
        CHECK(m.cap <= 2048); /* adding and removing the same keys does not make it grow */
        ck_map_free(&m);
    }
    CTEST("adding a key it already owns, while it moves") {
        ck_map m = {0};
        char k[16];
        ck_map_set(&m, "x0", 1);
        for (int i = 1; i < 2000; i++) {
            size_t at = 0;
            const char *key;
            ck_map_next(&m, &at, &key, NULL);
            char want[16];
            strcpy(want, key);
            ck_map_remove(&m, key), ck_map_set(&m, key, i); /* key's own memory may go away in here */
            CHECK(ck_map_find(&m, want) && *ck_map_find(&m, want) == i);
            sprintf(k, "x%d", i), ck_map_set(&m, k, i);
        }
        CHECK_EQ_INT(m.n, 2000);
        ck_map_free(&m);
    }
    CTEST("a removed key whose hash is 0") {
        ck_map m = {0};
        const char *key = "djpcfada"; /* found by trying billions; if the hash function changes, this tests nothing special */
        ck_map_set(&m, key, 1);
        CHECK(ck_map_remove(&m, key) && !ck_map_find(&m, key) && !ck_map_remove(&m, key));
        ck_map_set(&m, key, 2);
        CHECK(m.n == 1 && *ck_map_find(&m, key) == 2);
        ck_map_free(&m);
    }
    CTEST("get") {
        ck_map m = {0};
        int64_t v = 7;
        CHECK(!ck_map_get(&m, "a", &v) && v == 7);
        ck_map_set(&m, "a", 0), ck_map_set(&m, "b", INT64_MIN);
        CHECK(ck_map_get(&m, "a", &v) && v == 0 && ck_map_get(&m, "b", &v) && v == INT64_MIN);
        ck_map_remove(&m, "a");
        CHECK(!ck_map_get(&m, "a", &v) && v == INT64_MIN);
        ck_map_free(&m);
    }
    CTEST("removed keys give their memory back") {
        ck_map m = {0};
        char k[80];
        PROCESS_MEMORY_COUNTERS before, after;
        GetProcessMemoryInfo(GetCurrentProcess(), &before, sizeof before);
        for (int i = 0; i < 1000000; i++) {
            sprintf(k, "a key of about sixty letters, different every time, number %d", i);
            ck_map_set(&m, k, i);
            ck_map_remove(&m, k);
        }
        GetProcessMemoryInfo(GetCurrentProcess(), &after, sizeof after);
#ifndef CKIT_CHECK_MEMORY /* which holds back what was freed */
        CHECK(after.PagefileUsage < before.PagefileUsage + 10000000);
#endif /* all of them together are 64 MB */
        ck_map_free(&m);
    }
    CTEST("a million keys") {
        ck_map m = {0};
        char k[32];
        int wrong = 0;
        for (int i = 0; i < 1000000; i++) sprintf(k, "C:/music/%d.mp3", i), ck_map_set(&m, k, i);
        for (int i = 0; i < 1000000; i++) {
            sprintf(k, "C:/music/%d.mp3", i);
            int64_t *v = ck_map_find(&m, k);
            wrong += !v || *v != i;
        }
        CHECK_EQ_INT(wrong, 0);
        ck_map_free(&m);
    }
    CTEST("keys by length, with NULs in them") {
        ck_map m = {0};
        *ck_map_add_n(&m, "a\0b", 3) = 1, *ck_map_add_n(&m, "a\0c", 3) = 2, *ck_map_add_n(&m, "abcdef", 1) = 3;
        CHECK_EQ_INT(m.n, 3);
        CHECK(*ck_map_find_n(&m, "a\0b", 3) == 1 && *ck_map_find_n(&m, "a\0c", 3) == 2 && *ck_map_find(&m, "a") == 3);
        CHECK(!ck_map_find_n(&m, "a\0", 2) && !ck_map_find_n(&m, "", 0));
        char k[8] = {0};
        for (int i = 0; i < 5000; i++) memcpy(k + 1, &i, 4), *ck_map_add_n(&m, k, 8) = i;
        int wrong = 0;
        for (int i = 0; i < 5000; i++) {
            memcpy(k + 1, &i, 4);
            int64_t *v = ck_map_find_n(&m, k, 8);
            wrong += !v || *v != i;
        }
        CHECK(!wrong && *ck_map_find_n(&m, "a\0c", 3) == 2);
        ck_map_free(&m);
    }
}

CTEST_MAIN()
