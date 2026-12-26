#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cksecret.h"
#include "ckpath.h"

#include <stdlib.h>
#include <string.h>

#define DIR_NAME "tests/bin/secret_tmp"

CTEST_SUITE("secrets") {
    CTEST("sealed bytes come back the same, and say nothing while sealed") {
        const char secret[] = "sk-live-\0-with a zero and \xc3\xa9 in it";
        size_t n = 0, m = 0;
        char *sealed = ck_secret_seal(secret, sizeof secret, &n);
        CHECK(sealed && n > sizeof secret);
        bool shows = false;
        for (size_t i = 0; sealed && i + 7 <= n; i++) shows |= !memcmp(sealed + i, "sk-live", 7);
        CHECK(!shows);
        char *back = ck_secret_open(sealed, n, &m);
        CHECK(back && m == sizeof secret && !memcmp(back, secret, m) && back[m] == 0);
        char *twice = ck_secret_seal(secret, sizeof secret, &m); /* never the same bytes twice: nobody can tell two equal secrets */
        CHECK(twice && (m != n || memcmp(twice, sealed, n)));
        free(twice), free(back);

        sealed[n / 2] ^= 1; /* changed on the way */
        CHECK(!ck_secret_open(sealed, n, &m));
        CHECK_EQ_STR(ck_error(), "It was not saved by this Windows account on this PC, or it is damaged");
        CHECK(!ck_secret_open("not sealed at all", 17, NULL) && !ck_secret_open("", 0, NULL));
        free(sealed);

        sealed = ck_secret_seal("", 0, &n); /* nothing is a secret too */
        back = sealed ? ck_secret_open(sealed, n, &m) : NULL;
        CHECK(back && m == 0 && !back[0]);
        free(back), free(sealed);
        char w[] = "wipe me";
        ck_secret_wipe(w, sizeof w);
        CHECK(!memcmp(w, "\0\0\0\0\0\0\0", sizeof w));
        ck_secret_wipe(NULL, 0), ck_secret_forget(NULL);
    }
    CTEST("a secret in a file") {
        ck_remove_tree(DIR_NAME);
        CHECK(ck_make_dirs(DIR_NAME));
        const char *path = DIR_NAME "/tok\xc3\xa9n.secret";
        char *t = ck_secret_load(path);
        CHECK(!t);
        CHECK_EQ_STR(ck_error(), ""); /* none there: nothing went wrong */
        CHECK(ck_secret_save(path, "refresh-token-123"));
        size_t n;
        char *raw = ck_read_file(path, &n);
        CHECK(raw && n > 17 && !ck_find_nocase(raw, "refresh")); /* (as far as text goes) */
        free(raw);
        t = ck_secret_load(path);
        CHECK(t && !strcmp(t, "refresh-token-123"));
        ck_secret_forget(t);
        CHECK(ck_secret_save(path, "a newer one") && (t = ck_secret_load(path)) && !strcmp(t, "a newer one"));
        ck_secret_forget(t);
        CHECK(ck_secret_save(path, "") && (t = ck_secret_load(path)) && !*t);
        ck_secret_forget(t);

        CHECK(ck_write_file(path, "plain text, by mistake", 22));
        CHECK(!ck_secret_load(path));
        CHECK(ck_starts(ck_error(), "Can't read the secret in " DIR_NAME) && ck_ends(ck_error(), ": It was not saved by this Windows account on this PC, or it is damaged"));
        CHECK(!ck_secret_save(DIR_NAME "/no/such/folder/x.secret", "x") && ck_error()[0]);
        size_t m;
        char *sealed = ck_secret_seal("a\0b", 3, &m); /* bytes that are not text */
        CHECK(sealed && ck_write_file(path, sealed, m) && !ck_secret_load(path) && ck_ends(ck_error(), "is not text"));
        free(sealed);
        ck_remove_tree(DIR_NAME);
    }
}
CTEST_MAIN()
