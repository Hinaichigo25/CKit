/* ckargs.h - what was typed after a program's name: "food add Bread --price 2.47 --look". Part of ckit::base.

       static const char *const flags[] = {"--look", NULL};                 options that stand alone
       static const char *const options[] = {"--price", "--year", NULL};    options with a value after them
       ck_cmd c = {0};
       if (!ck_cmd_read(&c, argv + 2, argc - 2, flags, options)) return fprintf(stderr, "%s\n", ck_error()), 2;
       const char *name = ck_cmd_plain(&c, 0);                              "Bread"; NULL if nothing was given
       double price = 0;
       if (!ck_cmd_num(&c, "--price", &price)) return fprintf(stderr, "%s\n", ck_error()), 2;
       bool look = ck_cmd_flag(&c, "--look");
       ck_cmd_free(&c);

   ck_args (ckrun.h) gives argv in UTF-8, which main's own is not on Windows.

   A value may follow its option as the next word or after an "=": --price 2.47 or --price=2.47. An option given twice
   counts the last time. Everything after a lone "--" is plain, whatever it looks like. A word that starts with "--"
   and is in neither list is a mistake and is refused; a word with one "-" is an option only if a list has it, so -5
   and a lone - stay plain. */
#ifndef CKIT_CKARGS_H
#define CKIT_CKARGS_H

#include "base.h"

typedef struct ck_cmd {
    const char **plain; /* the words that are neither an option nor an option's value, in order */
    size_t nplain, plain_cap;
    const char **given; /* name and value in turn; the value is NULL for a flag */
    size_t ngiven, given_cap;
} ck_cmd;

/* args[0 .. n) are the words; they are pointed at, not copied, so keep them as long as c. Either list may be NULL.
   False with the reason in ck_error(): an option nobody listed, a value that is missing, or one given to a flag. */
bool ck_cmd_read(ck_cmd *c, const char *const *args, size_t n, const char *const *flags, const char *const *options);
void ck_cmd_free(ck_cmd *c);

const char *ck_cmd_plain(const ck_cmd *c, size_t i);       /* NULL past the last */
bool ck_cmd_flag(const ck_cmd *c, const char *name);       /* it was given */
const char *ck_cmd_text(const ck_cmd *c, const char *name); /* its value, or NULL if it was not given */
/* These leave *out alone when the option was not given, and are false only for a value that is not such a number. "$2.47"
   and "52%" are not: only the program knows whether 52% is 52 or 0.52. One that wants to take them asks ck_cmd_text,
   steps over the sign and gives the rest to ck_parse_num (base.h). */
bool ck_cmd_num(const ck_cmd *c, const char *name, double *out);
bool ck_cmd_int(const ck_cmd *c, const char *name, int64_t min, int64_t max, int64_t *out);

#endif
