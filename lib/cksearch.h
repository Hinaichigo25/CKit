/* cksearch.h - finding what someone typed in a list of names, the way people expect it: capitals and accents don't
   matter, the words may come in any order, a word may be only begun, and a slip of the finger is forgiven.
   Part of ckit::base.

       ck_search *s = ck_search_open();
       for (size_t i = 0; i < n; i++) ck_search_add(s, title[i]);      once
       ...
       ck_search_hit hits[50];
       size_t found = ck_search_find(s, typed, hits, 50);              at every key press; best first
       for (size_t i = 0; i < found; i++) show(title[hits[i].at]);

   "beyonce deja" finds "Beyoncé – Déjà Vu", "resturant" finds "Restaurant Week", "strasse" finds "Straße".
   Every word typed must be found. How much may be wrong depends on the word's length: nothing in words of up to
   3 characters, one slip up to 7, two from 8 on. A slip is one character too many, missing, wrong, or two swapped.
   For one text there is ck_search_score; for a rule of your own, ck_search_key and ck_slips. */
#ifndef CKIT_CKSEARCH_H
#define CKIT_CKSEARCH_H

#include "base.h"

/* The text as searching sees it: small letters without accents ("Ærø" gives "aero", "ß" gives "ss"), what is no
   letter or digit taken as one space, apostrophes left out ("don't" gives "dont"). Two texts with the same key are
   the same to a search. Caller frees. */
char *ck_search_key(const char *text);
void ck_search_key_add(ck_text *out, const char *text); /* the same, added to out */

/* How many slips turn a into b, counted in characters. Never more than most + 1, which stands for "more than most":
   a limit makes it quick. Give keys, or whatever should count as written: this does not fold anything. */
int ck_slips(const char *a, const char *b, int most);

/* How well text fits what was typed: 0 if it does not, more for a better fit (whole words over begun words over
   parts of words over words with slips; earlier and shorter over later and longer). */
int ck_search_score(const char *text, const char *typed);

/* ---- many texts, searched again and again: each is made ready once ---- */

typedef struct ck_search ck_search;
typedef struct {
    size_t at; /* which text: the number ck_search_add gave */
    int score; /* as ck_search_score */
} ck_search_hit;

ck_search *ck_search_open(void);
void ck_search_close(ck_search *s);                    /* nothing happens for NULL */
size_t ck_search_add(ck_search *s, const char *text);  /* its number: 0, 1, 2 ... The text itself is not kept */
size_t ck_search_count(const ck_search *s);
void ck_search_clear(ck_search *s);                    /* empty again; numbers start at 0 */
/* The best fits for what was typed, best first, equal ones in the order they were added; at most max of them.
   Returns how many it wrote. Nothing typed (or nothing but signs) finds nothing. Only reads s, so several threads may
   search at once as long as none adds. */
size_t ck_search_find(const ck_search *s, const char *typed, ck_search_hit *out, size_t max);

#endif
