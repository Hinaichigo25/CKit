/* ckvec.h - searching by closeness: many rows of numbers scored against a question, and the best of them picked.
   Part of ckit::base. The rows usually come from a model (ckembed.h) and have length 1, so a score is 1 for the same
   meaning and around 0 for none in common.

       float *scores = ck_alloc(n * sizeof *scores);
       ck_vec_scores(rows, n, dim, question, 1, scores);
       ck_vec_hit best[10];
       size_t found = ck_vec_top(scores, n, 1, 10, best);       best[0].at is the row that fits best

   Rows may also be kept as half-size numbers (16 bits each, "float16"), which halves the file and the memory and
   costs no accuracy worth naming for this.

   A score is ck_dotf's (ckmath.h) to the last bit, on every processor and from whole or half-size rows alike. Large
   tables are split over the cores. */
#ifndef CKIT_CKVEC_H
#define CKIT_CKVEC_H

#include "base.h"

/* Stretches or shrinks v to length 1 and gives the length it had. A row of zeros stays as it is and gives 0. */
float ck_vec_unit(float *v, size_t dim);

/* Every row against every question: out[r * nq + j] is row r with question j. rows holds n * dim numbers, questions
   nq * dim, out n * nq. */
void ck_vec_scores(const float *rows, size_t n, size_t dim, const float *questions, size_t nq, float *out);
void ck_vec_scores_half(const uint16_t *rows, size_t n, size_t dim, const float *questions, size_t nq, float *out);

typedef struct {
    size_t at; /* which one */
    float score;
} ck_vec_hit;
/* The k highest of n scores, best first, into out; returns how many, which is less than k only if there are fewer.
   Equal scores come in their own order, and what is not a number is skipped. The scores are scores[0], scores[step],
   scores[2 * step] ...: step 1 for a plain list, or nq and scores + j for question j of ck_vec_scores' table. */
size_t ck_vec_top(const float *scores, size_t n, size_t step, size_t k, ck_vec_hit *out);

/* Half-size numbers and back. To half rounds to the nearest; what is too large becomes infinity. */
void ck_half_to_float(const uint16_t *from, float *to, size_t n);
void ck_float_to_half(const float *from, uint16_t *to, size_t n);

#endif
