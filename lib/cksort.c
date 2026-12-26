#include "cksort.h"

typedef int compare(const void *, const void *);

/* Merging like CK_SORT_WITH, for items of any size. It branches, unlike there: while a comparison waits for memory,
   the processor guesses the result and already fetches the next item. Inlined once for each common size. */
static inline __attribute__((always_inline)) void merge_sort(char *v, size_t n, size_t size, compare *cmp) {
    const size_t run = 8;
    char *spare = ck_alloc(n * size), *from = v, *to = spare; /* its first item is also the spare one below */
    for (size_t lo = 0; lo < n; lo += run)
        for (size_t i = lo + 1; i < n && i < lo + run; i++) {
            size_t k = i;
            while (k > lo && cmp(v + i * size, v + (k - 1) * size) < 0) k--;
            if (k == i) continue;
            memcpy(spare, v + i * size, size);
            for (size_t m = i; m > k; m--) memcpy(v + m * size, v + (m - 1) * size, size);
            memcpy(v + k * size, spare, size);
        }
    for (size_t w = run; w < n; w *= 2) {
        for (size_t lo = 0; lo < n; lo += 2 * w) {
            size_t mid = n - lo < w ? n : lo + w, hi = n - mid < w ? n : mid + w;
            const char *a = from + lo * size, *b = from + mid * size, *am = b, *bm = from + hi * size;
            char *o = to + lo * size;
            if (mid < hi && cmp(b, b - size) < 0)
                while (a < am && b < bm) {
                    if (cmp(b, a) < 0) memcpy(o, b, size), b += size;
                    else memcpy(o, a, size), a += size;
                    o += size;
                }
            memcpy(o, a, (size_t)(am - a));
            memcpy(o + (am - a), b, (size_t)(bm - b));
        }
        char *t = from;
        from = to;
        to = t;
    }
    if (from != v) memcpy(v, from, n * size);
    free(spare);
}

void ck_sort(void *v, size_t n, size_t size, compare *cmp) {
    if (n < 2 || !size) return;
    switch (size) {
    case 4: merge_sort(v, n, 4, cmp); break;
    case 8: merge_sort(v, n, 8, cmp); break;
    case 16: merge_sort(v, n, 16, cmp); break;
    case 24: merge_sort(v, n, 24, cmp); break;
    case 32: merge_sort(v, n, 32, cmp); break;
    case 40: merge_sort(v, n, 40, cmp); break;
    case 48: merge_sort(v, n, 48, cmp); break;
    default: merge_sort(v, n, size, cmp);
    }
}

/* ---------------------------------------------------------------- numbers */

CK_SORT_FN(sort_keys, uint64_t, *a < *b)

#define DIGIT_BITS 11
#define DIGITS 6 /* 6 * 11 covers 64 bits */
#define DIGIT(k, d) ((k) >> (d) * DIGIT_BITS & ((1u << DIGIT_BITS) - 1))

/* Whole keys, one 11-bit digit at a time from the lowest: no comparing at all. */
static void radix(uint64_t *v, size_t n) {
    size_t (*count)[1 << DIGIT_BITS] = ck_calloc(DIGITS, sizeof *count);
    uint64_t *spare = ck_alloc(n * sizeof *spare), *from = v, *to = spare;
    for (size_t i = 0; i < n; i++)
        for (int d = 0; d < DIGITS; d++) count[d][DIGIT(v[i], d)]++;
    for (int d = 0; d < DIGITS; d++) {
        size_t *c = count[d], sum = 0;
        if (c[DIGIT(from[0], d)] == n) continue; /* the same digit everywhere */
        for (size_t i = 0; i < 1 << DIGIT_BITS; i++) {
            size_t k = c[i];
            c[i] = sum;
            sum += k;
        }
        for (size_t i = 0; i < n; i++) to[c[DIGIT(from[i], d)]++] = from[i];
        uint64_t *t = from;
        from = to;
        to = t;
    }
    if (from != v) memcpy(v, from, n * sizeof *v);
    free(spare);
    free(count);
}

void ck_sort_doubles(double *v, size_t n) {
    const uint64_t sign = 1ull << 63, inf = 0x7FFull << 52;
    uint64_t small[64], *k = n <= 64 ? small : ck_alloc(n * sizeof *k);
    for (size_t i = 0; i < n; i++) { /* to whole numbers that sort the same way */
        uint64_t b;
        memcpy(&b, &v[i], 8);
        if ((b & ~sign) > inf) b &= ~sign; /* NaN */
        k[i] = b & sign ? ~b : b | sign;
    }
    if (n < 1500) sort_keys(k, n);
    else radix(k, n);
    for (size_t i = 0; i < n; i++) {
        uint64_t b = k[i] & sign ? k[i] & ~sign : ~k[i];
        memcpy(&v[i], &b, 8);
    }
    if (k != small) free(k);
}

/* ---------------------------------------------------------------- texts */

typedef struct {
    uint64_t head; /* 8 bytes of the text as one number that sorts the same way */
    char *s;
} text_key;

CK_SORT_FN(sort_heads, text_key, a->head < b->head)

/* Sorts texts whose first `at` bytes are the same. Skips what else they all share, sorts by the next 8 bytes, and
   goes on with each group that is still equal. So a long shared beginning, as in file paths, is read only once. */
static void sort_texts(text_key *k, size_t n, size_t at) {
    size_t same = SIZE_MAX;
    for (size_t i = 1; i < n && same; i++) {
        const char *a = k[0].s + at, *b = k[i].s + at;
        size_t c = 0;
        while (c < same && a[c] && a[c] == b[c]) c++;
        same = c;
    }
    at += same;
    for (size_t i = 0; i < n; i++) {
        uint64_t h = 0;
        const unsigned char *s = (const unsigned char *)k[i].s + at;
        for (int c = 0, shift = 56; c < 8 && s[c]; c++, shift -= 8) h |= (uint64_t)s[c] << shift;
        k[i].head = h;
    }
    sort_heads(k, n);
    for (size_t i = 0, j; i < n; i = j) {
        for (j = i + 1; j < n && k[j].head == k[i].head;) j++;
        if (j - i > 1 && (k[i].head & 0xFF)) sort_texts(k + i, j - i, at + 8); /* a last byte of 0: they ended */
    }
}

void ck_sort_texts(char **v, size_t n) {
    if (n < 2) return;
    text_key *k = ck_alloc(n * sizeof *k);
    for (size_t i = 0; i < n; i++) k[i].s = v[i];
    sort_texts(k, n, 0);
    for (size_t i = 0; i < n; i++) v[i] = k[i].s;
    free(k);
}
