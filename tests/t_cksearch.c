#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "cksearch.h"
#include "cktime.h"

#include <stdlib.h>
#include <string.h>

#define KEY(text, want)                  \
    do {                                 \
        char *k_ = ck_search_key(text);  \
        CHECK_EQ_STR(k_, want);          \
        free(k_);                        \
    } while (0)
#define FINDS(text, typed) CHECK(ck_search_score(text, typed) > 0)
#define MISSES(text, typed) CHECK(ck_search_score(text, typed) == 0)
#define BETTER(text_a, text_b, typed) CHECK(ck_search_score(text_a, typed) > ck_search_score(text_b, typed))

CTEST_SUITE("search") {
    CTEST("the key: small letters, no accents, signs as one space") {
        KEY("", "");
        KEY("Hello, World!", "hello world");
        KEY("  --Already   spaced--  ", "already spaced");
        KEY("Beyonc\xc3\xa9 \xe2\x80\x93 D\xc3\xa9j\xc3\xa0 Vu (feat. Jay-Z)", "beyonce deja vu feat jay z");
        KEY("Stra\xc3\x9f" "e", "strasse");
        KEY("\xc3\x86r\xc3\xb8 \xc5\x81\xc3\xb3" "d\xc5\xba \xc3\x9e\xc3\xb3r", "aero lodz thor");
        KEY("e\xcc\x81t\xc3\xa9", "ete");                       /* an accent as a character of its own, and built in */
        KEY("don't can\xe2\x80\x99t", "dont cant");             /* both apostrophes */
        KEY("\xd0\x9c\xd0\xbe\xd1\x81\xd0\xba\xd0\xb2\xd0\xb0 \xd0\x99\xd0\x81", "\xd0\xbc\xd0\xbe\xd1\x81\xd0\xba\xd0\xb2\xd0\xb0 \xd0\xb8\xd0\xb5"); /* Cyrillic: small, and Й Ё without their marks */
        KEY("\xce\x91\xce\xb8\xce\xae\xce\xbd\xce\xb1", "\xce\xb1\xce\xb8\xce\xb7\xce\xbd\xce\xb1"); /* Greek */
        KEY("\xe6\x9d\xb1\xe4\xba\xac\xe3\x80\x81\xe5\xa4\xa7\xe9\x98\xaa", "\xe6\x9d\xb1\xe4\xba\xac \xe5\xa4\xa7\xe9\x98\xaa"); /* a Japanese comma separates */
        KEY("\xef\xbc\xa1\xef\xbc\xa2\xef\xbc\x91", "ab1");     /* full-width letters */
        KEY("\xef\xac\x81nd \xe2\x84\xa2 \xc2\xbd", "find tm 12"); /* the fi letter, a trademark sign, a half */
        KEY("\xed\x95\x9c\xea\xb5\xad", "\xed\x95\x9c\xea\xb5\xad"); /* Korean stays as it is */
        KEY("C++ & C#", "c c");
        KEY("file_name-v2.FINAL.txt", "file name v2 final txt");
        KEY("\xf0\x9f\x8e\xb5 Song \xf0\x9f\x8e\xb5", "song");   /* emoji are signs */
        KEY("\xff\xfe broken", "broken");                         /* bytes that are no text do no harm */
        ck_text t = {0};
        ck_add(&t, "kept:");
        ck_search_key_add(&t, " Two  Words ");
        CHECK_EQ_STR(ck_cstr(&t), "kept:two words");
        ck_text_free(&t);
    }
    CTEST("slips: too many, missing, wrong, swapped") {
        CHECK_EQ_INT(ck_slips("", "", 2), 0);
        CHECK_EQ_INT(ck_slips("same", "same", 0), 0);
        CHECK_EQ_INT(ck_slips("cat", "cart", 2), 1);
        CHECK_EQ_INT(ck_slips("cart", "cat", 2), 1);
        CHECK_EQ_INT(ck_slips("cat", "cut", 2), 1);
        CHECK_EQ_INT(ck_slips("form", "from", 2), 1);
        CHECK_EQ_INT(ck_slips("kitten", "sitting", 3), 3);
        CHECK_EQ_INT(ck_slips("kitten", "sitting", 2), 3); /* more than 2 */
        CHECK_EQ_INT(ck_slips("abc", "", 5), 3);
        CHECK_EQ_INT(ck_slips("", "abcdef", 2), 3);
        CHECK_EQ_INT(ck_slips("abcdef", "ghijkl", 10), 6);
        CHECK_EQ_INT(ck_slips("ab", "ba", 1), 1);
        CHECK_EQ_INT(ck_slips("ca", "abc", 3), 3); /* swapped letters are not then also moved apart */
        CHECK_EQ_INT(ck_slips("a", "b", 0), 1);
        CHECK_EQ_INT(ck_slips("a", "b", -4), 1);
        CHECK_EQ_INT(ck_slips("caf\xc3\xa9", "cafe", 2), 1); /* one character, not two bytes */
        CHECK_EQ_INT(ck_slips("\xe6\x9d\xb1\xe4\xba\xac", "\xe4\xba\xac\xe6\x9d\xb1", 2), 1);
        /* against the plain way of counting, for many pairs */
        uint32_t seed = 5;
        int wrong = 0;
        for (int t = 0; t < 20000; t++) {
            char a[12], b[12];
            int na, nb, d[13][13];
            seed = seed * 1664525u + 1013904223u, na = (int)(seed >> 28) % 11;
            seed = seed * 1664525u + 1013904223u, nb = (int)(seed >> 28) % 11;
            for (int i = 0; i < na; i++) seed = seed * 1664525u + 1013904223u, a[i] = (char)('a' + (seed >> 29) % 3);
            for (int i = 0; i < nb; i++) seed = seed * 1664525u + 1013904223u, b[i] = (char)('a' + (seed >> 29) % 3);
            a[na] = b[nb] = 0;
            for (int i = 0; i <= na; i++)
                for (int j = 0; j <= nb; j++) {
                    int v = !i ? j : !j ? i : d[i - 1][j - 1] + (a[i - 1] != b[j - 1]);
                    if (i && j && d[i - 1][j] + 1 < v) v = d[i - 1][j] + 1;
                    if (i && j && d[i][j - 1] + 1 < v) v = d[i][j - 1] + 1;
                    if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && d[i - 2][j - 2] + 1 < v) v = d[i - 2][j - 2] + 1;
                    d[i][j] = v;
                }
            for (int most = 0; most <= 4; most++) wrong += ck_slips(a, b, most) != (d[na][nb] > most ? most + 1 : d[na][nb]);
        }
        CHECK_EQ_INT(wrong, 0);
    }
    CTEST("what finds what") {
        const char *song = "Beyonc\xc3\xa9 \xe2\x80\x93 D\xc3\xa9j\xc3\xa0 Vu (feat. Jay-Z)";
        FINDS(song, "beyonce");
        FINDS(song, "BEYONC\xc3\x89");
        FINDS(song, "deja vu");
        FINDS(song, "vu deja");       /* any order */
        FINDS(song, "bey dej");       /* begun words */
        FINDS(song, "yonce");         /* a part of a word */
        FINDS(song, "beyonse");       /* one wrong */
        FINDS(song, "beyocne");       /* two swapped */
        FINDS(song, "beyonnce deja"); /* one too many */
        FINDS(song, "jay-z");
        FINDS(song, "  \xe2\x80\x93 deja!! ");
        MISSES(song, "beyonce nothing"); /* every word must be found */
        MISSES(song, "bxyxnce");         /* two slips are too many for 7 letters */
        MISSES(song, "vx");              /* and one for 2 */
        MISSES(song, "");
        MISSES(song, " -- ");
        MISSES("", "a");
        FINDS("Restaurant Week", "resturant");  /* 9 letters: up to two slips */
        FINDS("Restaurant Week", "restorant");
        FINDS("Restaurant Week", "restuarnt");
        FINDS("Restaurant Week", "restaurnt week");
        MISSES("Restaurant Week", "restaurnt wek"); /* three letters must be right */
        FINDS("Restaurant Week", "resturan");   /* begun, and a slip in it */
        MISSES("Restaurant Week", "rxstxurxnt");
        FINDS("Stra\xc3\x9f" "e", "strasse");
        FINDS("Strasse", "stra\xc3\x9f" "e");
        FINDS("\xd0\x9c\xd0\xbe\xd1\x81\xd0\xba\xd0\xb2\xd0\xb0", "\xd0\xbc\xd0\xbe\xd1\x81\xd0\xba\xd0\xb2\xd0\xb0");
        FINDS("\xd0\x9c\xd0\xbe\xd1\x81\xd0\xba\xd0\xb2\xd0\xb0", "\xd0\xbc\xd0\xbe\xd1\x81\xd0\xba\xd0\xb0"); /* a letter missing in 6 */
        FINDS("\xe6\x9d\xb1\xe4\xba\xac\xe9\x83\xbd", "\xe6\x9d\xb1\xe4\xba\xac"); /* no spaces in Japanese: a part is found */
        FINDS("don't stop", "dont");
        FINDS("dont stop", "don't");
        char longword[200];
        memset(longword, 'a', sizeof longword - 1), longword[sizeof longword - 1] = 0; /* longer than counts: no harm */
        FINDS(longword, longword);
        MISSES(longword, "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb");
        FINDS("one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen seventeen", "seventeen one");
    }
    CTEST("what ranks above what") {
        BETTER("Paris", "Parisian Nights", "paris");             /* the whole word */
        BETTER("Parisian Nights", "Comparison", "paris");        /* begun over a part */
        BETTER("Comparison", "Pariz", "paris");                  /* as typed over a slip */
        BETTER("Paris Texas", "Texas Paris", "paris");           /* it begins like the typing */
        BETTER("Paris", "Paris and a very long rest of the title that goes on", "paris");
        BETTER("Restaurant", "Restaurants", "restaurnt");        /* the whole word with a slip over a begun one */
        BETTER("Hello World", "Hello Word", "hello world");
        CHECK(ck_search_score("Paris", "paris") == ck_search_score("PARIS", "par\xc3\xads"));
    }
    CTEST("many texts: the best first, and no more than asked for") {
        ck_search *s = ck_search_open();
        const char *titles[] = {"Comparison of things", "Paris", "Parisian Nights", "London", "Pariz", "paris", "Texas Paris", "Par"};
        for (size_t i = 0; i < 8; i++) CHECK(ck_search_add(s, titles[i]) == i);
        CHECK(ck_search_count(s) == 8);
        ck_search_hit hits[8];
        size_t n = ck_search_find(s, "paris", hits, 8);
        CHECK_EQ_INT((int)n, 6);
        CHECK(hits[0].at == 1 && hits[1].at == 5 && hits[0].score == hits[1].score); /* equal ones in the order added */
        CHECK(hits[2].at == 6 && hits[3].at == 2 && hits[4].at == 0 && hits[5].at == 4);
        for (size_t i = 1; i < n; i++) CHECK(hits[i - 1].score >= hits[i].score && hits[i].score > 0);
        CHECK(ck_search_find(s, "paris", hits, 2) == 2 && hits[0].at == 1 && hits[1].at == 5);
        CHECK(ck_search_find(s, "paris", hits, 0) == 0 && ck_search_find(s, "", hits, 8) == 0 && ck_search_find(s, "zzzz", hits, 8) == 0);
        CHECK(ck_search_find(s, "london", hits, 8) == 1 && hits[0].at == 3);
        CHECK(ck_search_find(s, "pariss", hits, 8) >= 3); /* six letters, one too many: still Paris, paris and Pariz... */
        ck_search_hit one[1], three[3]; /* asking for fewer gives the first of the same list */
        CHECK(ck_search_find(s, "paris", one, 1) == 1 && one[0].at == 1);
        CHECK(ck_search_find(s, "paris", three, 3) == 3 && three[0].at == 1 && three[1].at == 5 && three[2].at == 6);
        CHECK(ck_search_find(s, "par", hits, 8) == 7 && hits[0].at == 7); /* "Par" itself */
        ck_search_clear(s);
        CHECK(ck_search_count(s) == 0 && ck_search_find(s, "paris", hits, 8) == 0 && ck_search_add(s, "Paris again") == 0);
        CHECK(ck_search_find(s, "again", hits, 8) == 1);
        ck_search_close(s);
        ck_search_close(NULL);
    }
    CTEST("how fast: 100,000 names") {
        static const char *const parts[] = {"north", "river", "silver", "garden", "caf\xc3\xa9", "midnight", "station", "electric", "paper", "moon", "stra\xc3\x9f" "e", "winter",
                                            "restaurant", "blue", "harbour", "echo", "glass", "mountain", "little", "radio", "summer", "velvet", "morning", "window"};
        ck_search *s = ck_search_open();
        uint32_t seed = 1;
        ck_text t = {0};
        double t0 = ck_seconds();
        for (int i = 0; i < 100000; i++) {
            ck_text_clear(&t);
            seed = seed * 1664525u + 1013904223u;
            int words = 2 + (int)(seed >> 30);
            for (int w = 0; w < words; w++) seed = seed * 1664525u + 1013904223u, ck_addf(&t, "%s%s", w ? " " : "", parts[(seed >> 8) % 24]);
            ck_addf(&t, " %d", i);
            ck_search_add(s, ck_cstr(&t));
        }
        double made = ck_seconds() - t0;
        ck_search_hit hits[20];
        const char *typed[] = {"silver moon", "resturant", "midnigth radio 99", "zzzzzzzz", "cafe", "e"};
        printf("  making ready: %.0f ms\n", made * 1000);
        for (int q = 0; q < 6; q++) {
            double best = 1e9;
            size_t n = 0;
            for (int r = 0; r < 5; r++) {
                t0 = ck_seconds();
                n = ck_search_find(s, typed[q], hits, 20);
                double took = ck_seconds() - t0;
                if (took < best) best = took;
            }
            printf("  \"%s\": %.1f ms, %zu shown\n", typed[q], best * 1000, n);
            CHECK(best < 0.5);
            CHECK(q == 3 ? n == 0 : n == 20);
        }
        ck_text_free(&t);
        ck_search_close(s);
    }
}
CTEST_MAIN()
