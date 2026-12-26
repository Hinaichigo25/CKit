/* cktokens.h - text as the numbers a BERT language model reads ("WordPiece"), such as Snowflake's Arctic-Embed.
   Target ckit::tokens. ckembed.h goes on from here to the model's answer.

       ck_words *w = ck_words_load(folder);             the folder holds the model's vocab.txt
       ck_ids ids = ck_words_ids(w, "A storm at sea", 512);
       ... ids.v[0 .. ids.n) ...
       ck_ids_free(&ids);
       ck_words_free(w);

   The numbers are the same, one for one, as those of Hugging Face's `tokenizers` BertTokenizer: text is cleaned, Chinese
   characters stand alone, accents are taken off, capitals become small letters, words are cut at spaces and punctuation
   and then into the pieces the word list knows ("##" starts a piece inside a word), with [CLS] before and [SEP] after.
   A special word written out in the text ("[SEP]") counts as that word, as it does there.

   Text is UTF-8; bytes that are not are dropped. Words are not changed after loading, so threads can share one. */
#ifndef CKIT_CKTOKENS_H
#define CKIT_CKTOKENS_H

#include "base.h"

typedef struct ck_words ck_words;

typedef struct {
    int32_t *v;
    size_t n, cap;
} ck_ids;
void ck_ids_free(ck_ids *t);

/* The folder holds vocab.txt, one word a line. If tokenizer.json is there too, its special words are used; without it
   they are [PAD] [UNK] [CLS] [SEP] [MASK]. NULL with the reason in ck_error() if the list is missing or lacks one of
   [UNK] [CLS] [SEP] [PAD]. */
ck_words *ck_words_load(const char *folder);
void ck_words_free(ck_words *w);
int32_t ck_words_pad(const ck_words *w); /* the number that fills a short row up to the length of the longest */

/* At most max numbers, [CLS] and [SEP] included: what is over is cut off before [SEP]. Caller frees with ck_ids_free. */
ck_ids ck_words_ids(const ck_words *w, const char *text, size_t max);
/* The same for `before` followed by text, for models that want a question to start with an instruction. */
ck_ids ck_words_ids_with(const ck_words *w, const char *before, const char *text, size_t max);

#endif
