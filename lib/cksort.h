/* cksort.h - sorting. Every sort here is stable: items that are equal stay in the order they came in, so the
   same data always gives the same result. Needs room for a second copy while it runs. */
#ifndef CKIT_CKSORT_H
#define CKIT_CKSORT_H

#include <stdlib.h>
#include <string.h>

#include "base.h"

/* Makes a sort for one type, with the comparison built in: the fast way. a and b point to two items, and the
   expression says whether a belongs before b.

       CK_SORT_FN(sort_by_day, drop, a->day < b->day)
       sort_by_day(drops, n);

   For items that are pointers use ck_sort, which is faster there. Items are moved many times, so for large ones
   (over about 64 bytes) sort an array of pointers to them. */
#define CK_SORT_FN(name, T, before)          \
    CK_SORT_WITH(name##_with, T, int, before) \
    static inline void name(T *v, size_t n) { name##_with(v, n, 0); }

/* The same with one more value, called ctx, that the expression can use: name(v, n, ctx). */
#define CK_SORT_WITH(name, T, CTX, before)                                                                                \
    typedef T name##_item;                                                                                                \
    static inline bool name##_before(const name##_item *a, const name##_item *b, CTX ctx) {                               \
        (void)ctx;                                                                                                        \
        return (before);                                                                                                  \
    }                                                                                                                     \
    static void name(name##_item *v, size_t n, CTX ctx) {                                                                 \
        const size_t run = 16;                                                                                            \
        for (size_t lo = 0; lo < n; lo += run)                                                                            \
            for (size_t i = lo + 1; i < n && i < lo + run; i++) {                                                         \
                if (!name##_before(&v[i], &v[i - 1], ctx)) continue;                                                      \
                name##_item x = v[i];                                                                                     \
                size_t k = i;                                                                                             \
                do v[k] = v[k - 1];                                                                                       \
                while (--k > lo && name##_before(&x, &v[k - 1], ctx));                                                    \
                v[k] = x;                                                                                                 \
            }                                                                                                             \
        if (n <= run) return;                                                                                             \
        name##_item *spare = ck_alloc(n * sizeof *v), *from = v, *to = spare;                                             \
        for (size_t w = run; w < n; w *= 2) {                                                                             \
            for (size_t lo = 0; lo < n; lo += 2 * w) {                                                                    \
                size_t mid = n - lo < w ? n : lo + w, hi = n - mid < w ? n : mid + w;                                     \
                const name##_item *i = from + lo, *j = from + mid, *im = j, *jm = from + hi;                              \
                name##_item *o = to + lo;                                                                                 \
                if (mid < hi && name##_before(j, j - 1, ctx)) /* otherwise the two are in order already */                \
                    while (i < im && j < jm) { /* no branch to guess wrong: the comparison picks the address */           \
                        ptrdiff_t second = name##_before(j, i, ctx);                                                      \
                        *o++ = *(const name##_item *)((const char *)i + (((const char *)j - (const char *)i) & -second)); \
                        j += second;                                                                                      \
                        i += 1 - second;                                                                                  \
                    }                                                                                                     \
                memcpy(o, i, (size_t)((const char *)im - (const char *)i));                                               \
                o += im - i;                                                                                              \
                memcpy(o, j, (size_t)((const char *)jm - (const char *)j));                                               \
            }                                                                                                             \
            name##_item *t = from;                                                                                        \
            from = to;                                                                                                    \
            to = t;                                                                                                       \
        }                                                                                                                 \
        if (from != v) memcpy(v, from, n * sizeof *v);                                                                    \
        free(spare);                                                                                                      \
    }

/* Takes the same four things as qsort. */
void ck_sort(void *v, size_t n, size_t size, int (*cmp)(const void *, const void *));
void ck_sort_doubles(double *v, size_t n);     /* smallest first, NaN last */
void ck_sort_texts(char **v, size_t n);        /* in strcmp's order */

#endif
