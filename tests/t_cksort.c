#include "ctest.h"
#include "cksort.h"

static uint64_t seed = 88172645463325252ull;
static uint64_t rnd(void) { return seed ^= seed << 13, seed ^= seed >> 7, seed ^= seed << 17; }

typedef struct { int key, place; } small;
typedef struct { char pad[90]; short key; int place; } large; /* an odd size */
typedef struct { char name[5]; } odd;

CK_SORT_FN(sort_small, small, a->key < b->key)
CK_SORT_FN(sort_large, large, a->key < b->key)
CK_SORT_FN(sort_names, const char *, strcmp(*a, *b) < 0)
CK_SORT_WITH(sort_far, int, const int *, abs(*a - *ctx) > abs(*b - *ctx))

static int by_key(const void *a, const void *b) { return ((const small *)a)->key - ((const small *)b)->key; }
static int by_large(const void *a, const void *b) { return ((const large *)a)->key - ((const large *)b)->key; }
static int by_odd(const void *a, const void *b) { return strncmp(a, b, 5); }
static int by_double(const void *a, const void *b) { double x = *(const double *)a, y = *(const double *)b; return (x > y) - (x < y); }
static int by_text(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

/* random, few different, sorted, reversed, sorted with a few out of place, saw */
static int pattern(int kind, size_t i, size_t n) {
    switch (kind) {
    case 0: return (int)(rnd() % 1000000) - 500000;
    case 1: return (int)(rnd() % 5);
    case 2: return (int)i;
    case 3: return (int)(n - i);
    case 4: return rnd() % 50 ? (int)i : (int)(rnd() % (n + 1));
    default: return (int)(i % 37);
    }
}

/* in order, equal ones in the order they came, and nothing lost: every place appears once */
#define CHECK_STABLE(v, n)                                                                                \
    do {                                                                                                  \
        size_t wrong_ = 0, sum_ = 0;                                                                      \
        for (size_t i_ = 0; i_ < (n); i_++) {                                                             \
            sum_ += (size_t)(v)[i_].place;                                                                \
            if (i_) wrong_ += (v)[i_ - 1].key > (v)[i_].key || ((v)[i_ - 1].key == (v)[i_].key && (v)[i_ - 1].place >= (v)[i_].place); \
            wrong_ += (v)[i_].key != keys[(v)[i_].place];                                                 \
        }                                                                                                 \
        CHECK(!wrong_ && ((n) == 0 || sum_ == (n) * ((n) - 1) / 2));                                      \
    } while (0)

CTEST_SUITE("sort") {
    CTEST("every way is stable and loses nothing") {
        static small a[5000], b[5000];
        static large c[5000], d[5000];
        static int keys[5000];
        for (size_t n = 0; n < 5000; n += n < 140 ? 1 : 1 + (size_t)(rnd() % 900))
            for (int kind = 0; kind < 6; kind++) {
                for (size_t i = 0; i < n; i++) {
                    int k = pattern(kind, i, n) % 30000;
                    keys[i] = k;
                    a[i] = b[i] = (small){k, (int)i};
                    c[i] = (large){.key = (short)k, .place = (int)i};
                    memset(c[i].pad, (int)i & 127, sizeof c[i].pad), d[i] = c[i];
                }
                sort_small(a, n), ck_sort(b, n, sizeof *b, by_key);
                sort_large(c, n), ck_sort(d, n, sizeof *d, by_large);
                CHECK_STABLE(a, n);
                CHECK_STABLE(b, n);
                CHECK_STABLE(c, n);
                CHECK_STABLE(d, n);
                int torn = 0;
                for (size_t i = 0; i < n; i++)
                    for (size_t k = 0; k < sizeof c[i].pad; k++) torn += c[i].pad[k] != (c[i].place & 127) || d[i].pad[k] != (d[i].place & 127);
                CHECK_EQ_INT(torn, 0);
            }
    }
    CTEST("odd sizes, like qsort") {
        static odd a[1000], b[1000];
        for (int i = 0; i < 1000; i++)
            for (int k = 0; k < 5; k++) a[i].name[k] = b[i].name[k] = (char)('a' + rnd() % 4);
        ck_sort(a, 1000, sizeof *a, by_odd), qsort(b, 1000, sizeof *b, by_odd);
        CHECK(memcmp(a, b, sizeof a) == 0);
        ck_sort(NULL, 0, 4, by_odd), ck_sort(a, 1, 5, by_odd);
    }
    CTEST("with a value of your own") {
        int v[] = {1, 5, 9, 4, 6, 20}, from = 5;
        const int want[] = {20, 1, 9, 4, 6, 5};
        sort_far(v, 6, &from);
        CHECK(memcmp(v, want, sizeof v) == 0);
    }
    CTEST("numbers, like qsort") {
        static double a[200000], b[200000];
        static const size_t sizes[] = {0, 1, 2, 3, 63, 64, 65, 1499, 1500, 1501, 4096, 200000};
        for (size_t s = 0; s < sizeof sizes / sizeof *sizes; s++)
            for (int kind = 0; kind < 4; kind++) {
                size_t n = sizes[s];
                for (size_t i = 0; i < n; i++) {
                    uint64_t r = rnd();
                    if (kind == 0) {
                        memcpy(&a[i], &r, 8);
                        if (isnan(a[i])) a[i] = r & 1 ? INFINITY : -INFINITY;
                    } else a[i] = kind == 1 ? (double)(int64_t)r / 1e17 : kind == 2 ? (double)(r % 7) - 3 : (double)(r % 100000) / 100;
                }
                memcpy(b, a, n * sizeof *a);
                ck_sort_doubles(a, n), qsort(b, n, sizeof *b, by_double);
                CHECK(memcmp(a, b, n * sizeof *a) == 0);
            }
    }
    CTEST("NaN goes last, minus zero before zero") {
        for (size_t n = 12; n <= 2400; n *= 200) {
            double *v = ck_alloc(n * sizeof *v);
            static const double some[] = {NAN, 1, 0.0, -0.0, -INFINITY, -NAN, INFINITY, -5e-324, 5e-324, -1, 0.0, -0.0};
            for (size_t i = 0; i < n; i++) v[i] = some[i % 12];
            ck_sort_doubles(v, n);
            size_t k = n / 12;
            CHECK(isinf(v[0]) && v[0] < 0 && v[k] == -1 && v[2 * k] == -5e-324);
            CHECK(v[3 * k] == 0 && signbit(v[3 * k]) && signbit(v[5 * k - 1]) && !signbit(v[5 * k]) && v[7 * k] == 5e-324);
            CHECK(isinf(v[10 * k - 1]) && isnan(v[10 * k]) && isnan(v[n - 1]));
            free(v);
        }
    }
    CTEST("texts, like qsort") {
        enum { N = 20000 };
        static char text[N][64], *a[N], *b[N];
        static const char *c[N];
        for (int kind = 0; kind < 5; kind++) {
            for (int i = 0; i < N; i++) {
                size_t n = rnd() % 20, o = kind == 1 ? (size_t)sprintf(text[i], "same") : 0;
                for (size_t k = 0; k < n && o < 23; k++) text[i][o++] = kind == 2 ? (char)(1 + rnd() % 255) : (char)('a' + rnd() % 2);
                text[i][o] = 0;
                if (kind == 3) sprintf(text[i], "D:/Audio files/Artist %d/Album number %d/%d.mp3", (int)(rnd() % 30), (int)(rnd() % 12), (int)(rnd() % 90));
                if (kind == 4) memset(text[i], 'z', 63), text[i][rnd() % 64] = 0; /* each one the start of the longer ones */
                a[i] = b[i] = text[i], c[i] = text[i];
            }
            ck_sort_texts(a, N), qsort(b, N, sizeof *b, by_text), sort_names(c, N);
            int wrong = 0, unstable = 0;
            for (int i = 0; i < N; i++) {
                wrong += strcmp(a[i], b[i]) != 0;
                unstable += (i && strcmp(a[i - 1], a[i]) == 0 && a[i - 1] > a[i]) || a[i] != c[i];
            }
            CHECK_EQ_INT(wrong, 0);
            CHECK_EQ_INT(unstable, 0);
        }
        ck_sort_texts(NULL, 0);
    }
}

CTEST_MAIN()
