/* base.h - what C's standard library lacks or does slowly: memory that never returns NULL, reasons for
   failures, arenas, growing text and lists, UTF-8, files by UTF-8 path, and fast exact number text.

   Every name starts with ck_, so an app can keep its own helpers while it moves over.
   Every path and text is UTF-8. Every growing type starts empty with {0}.
   memcpy, strlen, math and FILE reading stay the standard ones: ours were not faster. */
#ifndef CKIT_BASE_H
#define CKIT_BASE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <wchar.h>

#if defined(__MINGW32__) && !defined(__clang__)
#define CK_PRINTF(f, a) __attribute__((format(gnu_printf, f, a)))
#elif defined(__GNUC__) || defined(__clang__)
#define CK_PRINTF(f, a) __attribute__((format(printf, f, a)))
#else
#define CK_PRINTF(f, a)
#endif

/* ---- Memory. Running out ends the program with a message, so there is no NULL to check. ---- */

void *ck_alloc(size_t n);
void *ck_calloc(size_t count, size_t size);
void *ck_realloc(void *p, size_t n);
char *ck_strdup(const char *s);
char *ck_strndup(const char *s, size_t n);

/* Append to any array: CK_PUSH(list.v, list.n, list.cap, item). v starts NULL, n and cap (size_t) 0. */
#define CK_PUSH(v, n, cap, ...)                                              \
    do {                                                                     \
        if ((n) == (cap)) (v) = ck_grow((v), &(cap), (n) + 1, sizeof *(v));  \
        (v)[(n)++] = (__VA_ARGS__);                                          \
    } while (0)
void *ck_grow(void *v, size_t *cap, size_t need, size_t size);

/* ---- Why something failed. Functions here that return false, NULL or -1 for a failure leave the reason, in words:

           if (!ck_write_file(path, p, n)) show(ck_error());      Can't write D:\\a.txt: the disk is full

   Each thread has its own reason, and it stays until the next failure on that thread, so look right away.
   Questions such as ck_is_file are not failures and leave none. ---- */

const char *ck_error(void);  /* "" if nothing failed yet */
const char *ck_reason(void); /* only the last part, for a small message: "the disk is full". All of it if it has no parts */
bool ck_missing(void);       /* the last failure was only that the file or folder isn't there */
/* Leave a reason of your own; gives false, so: return ck_fail("%s has no price", name); */
bool ck_fail(const char *fmt, ...) CK_PRINTF(1, 2);
/* The same, followed by ": " and why, which is then what ck_reason gives. */
bool ck_fail_why(const char *why, const char *fmt, ...) CK_PRINTF(2, 3);
/* The same, followed by ": " and what an OS error code (GetLastError on Windows, errno on POSIX) means. */
bool ck_fail_code(unsigned long code, const char *fmt, ...) CK_PRINTF(2, 3);

/* ---- Arena: many small pieces that are all freed together. Not for several threads at once. ---- */

typedef struct ck_block ck_block;
typedef struct {
    char *at, *end;
    ck_block *blocks;
} ck_arena;

void *ck_arena_more(ck_arena *a, size_t n); /* used by ck_arena_alloc */
/* n bytes, aligned to 16, not cleared. */
static inline void *ck_arena_alloc(ck_arena *a, size_t n) {
    if (n >= (size_t)(a->end - a->at)) return ck_arena_more(a, n);
    char *p = a->at;
    /* every block is a multiple of 16 long, so rounding up never passes its end */
    a->at += (n + 15) & ~(size_t)15;
    return p;
}
char *ck_arena_strdup(ck_arena *a, const char *s);
char *ck_arena_strndup(ck_arena *a, const char *s, size_t n);
void ck_arena_reset(ck_arena *a); /* forget everything, keep a block for the next round */
void ck_arena_free(ck_arena *a);

/* ---- Growing text, always ending in a NUL ---- */

typedef struct {
    char *p;
    size_t len, cap;
} ck_text;

void ck_reserve(ck_text *t, size_t extra);
void ck_add(ck_text *t, const char *s);
void ck_addn(ck_text *t, const char *s, size_t n); /* s may be part of t itself */
void ck_addc(ck_text *t, char c);
void ck_addf(ck_text *t, const char *fmt, ...) CK_PRINTF(2, 3);
void ck_add_int(ck_text *t, int64_t v);
void ck_add_fixed(ck_text *t, double v, int places); /* like ck_addf(t, "%.*f", places, v) */
void ck_add_cp(ck_text *t, uint32_t cp);             /* one character */
const char *ck_cstr(const ck_text *t);               /* "" while empty */
char *ck_take(ck_text *t);                           /* the text (caller frees); t is empty again */
void ck_text_clear(ck_text *t);                      /* empty, but keeps its memory */
void ck_text_free(ck_text *t);
char *ck_format(const char *fmt, ...) CK_PRINTF(1, 2); /* caller frees */

/* ---- Time ---- */

double ck_seconds(void); /* since some moment in the past: take two and subtract. Setting the PC's clock doesn't change it */

/* ---- Measuring this program. ck_median and ck_percentile in ckmath.h go with it. ---- */

/* The PC's memory in use by this program (its working set), in bytes: now, and the most so far. Either may be NULL. */
void ck_memory_now(size_t *now, size_t *peak);
/* Makes Windows forget what it keeps of a file in memory, so the next read comes from the disk: for timing a cold start.
   The file isn't changed. It has no effect while something has the file open, this program too, and Windows doesn't tell. */
bool ck_file_uncache(const char *path);

/* ---- A list of texts it owns ---- */

typedef struct {
    char **v;
    size_t n, cap;
} ck_list;

void ck_list_add(ck_list *l, const char *s); /* copies s */
void ck_list_give(ck_list *l, char *s);      /* takes s over */
bool ck_list_has(const ck_list *l, const char *s);
void ck_list_remove(ck_list *l, size_t i); /* the rest keeps its order; nothing happens if there is no item i */
void ck_list_free(ck_list *l);

/* ---- Text helpers ---- */

bool ck_starts(const char *s, const char *with);
bool ck_ends(const char *s, const char *with);
/* The pieces of s between each sep, added to out: "a,,b" and "," give "a", "" and "b". Text without sep is one piece. */
void ck_split(ck_list *out, const char *s, const char *sep);
/* The lines of s, ended by \n or \r\n. A last line needs no ending, and an ending adds no empty line after it. */
void ck_split_lines(ck_list *out, const char *s);
char *ck_join_list(const ck_list *l, const char *sep);   /* "a", "b" and ", " give "a, b"; caller frees */
char *ck_trim(const char *s);                            /* without the spaces, tabs and line ends at both ends; caller frees */
char *ck_replace(const char *s, const char *what, const char *with); /* every what, left to right; caller frees */

/* Text into a fixed buffer, in place of snprintf and strcpy, which cut it short without a word. These say so: false, with
   the reason, when it did not fit. out then holds what fitted, still ends in a NUL, and never ends in half a character.

       char name[64];
       if (!CK_FMT(name, "%s (%d)", title, n)) return false;      CK_FMT takes the size from the array itself */
bool ck_fmt(char *out, size_t cap, const char *fmt, ...) CK_PRINTF(3, 4);
bool ck_copy(char *out, size_t cap, const char *s);
/* Refuses to compile for a pointer, whose sizeof would be the pointer's size, not the buffer's. */
#define CK_ARRAY_SIZE_(a) (sizeof(a) + 0 * sizeof(char[1 - 2 * __builtin_types_compatible_p(__typeof__(a), __typeof__(&(a)[0]))]))
#define CK_FMT(out, ...) ck_fmt((out), CK_ARRAY_SIZE_(out), __VA_ARGS__)
#define CK_COPY(out, s) ck_copy((out), CK_ARRAY_SIZE_(out), (s))

/* ---- UTF-8 ---- */

#define CK_BAD_CHAR 0xFFFDu /* stands in for anything that is not valid Unicode */

int ck_utf8_put(uint32_t cp, char out[4]); /* how many bytes it wrote, 1 to 4; no NUL */
uint32_t ck_utf8_next(const char **s);     /* the next character, moving *s past it; 0 at the end */
uint32_t ck_utf8_next_n(const char **s, const char *end); /* for text with a length: a NUL is a character like others. Call it while *s < end */
size_t ck_utf8_count(const char *s);       /* characters, like Python's len() */
wchar_t *ck_wide(const char *s);           /* to UTF-16 for Windows; caller frees */
char *ck_narrow(const wchar_t *w);         /* and back; caller frees */
wchar_t *ck_wide_path(const char *path);   /* the same, and paths over 260 characters work */

/* ---- Files. Long paths work everywhere here. Asking about a link asks what it leads to, like opening it does: one that
   leads nowhere is neither a file nor a folder. ck_remove and ck_replace_file act on the link itself. ---- */

FILE *ck_fopen(const char *path, const char *mode);
bool ck_is_file(const char *path);
bool ck_is_dir(const char *path);
int64_t ck_file_size(const char *path); /* -1 if there is no such file */
bool ck_remove(const char *path);       /* one file */
bool ck_copy_file(const char *from, const char *to); /* overwrites */
bool ck_make_dirs(const char *path);    /* with every missing parent; true if it is there already */
/* The whole file and a NUL after it (caller frees). NULL if any of it can't be read. */
char *ck_read_file(const char *path, size_t *len);
/* The same, but NULL for a file of more than max bytes, for files from anywhere. Checked on the opened file. */
char *ck_read_file_max(const char *path, size_t max, size_t *len);
bool ck_write_file(const char *path, const void *data, size_t len);
/* Writes path.tmp, puts it safely on the disk, then swaps it in: path is never half a file, even after a
   power cut. Slower than ck_write_file, and two threads must not save the same path at once. */
bool ck_replace_file(const char *path, const void *data, size_t len);

/* ---- Reading numbers strictly. atof and atoi turn "", "n/a" and "12,5" into a number without a word; these
   refuse anything but one whole number with spaces around it, and then leave *out alone. ---- */

bool ck_parse_num(const char *s, double *out);  /* 12, -0.5, 1e3; not nan, inf, hex, or past what a double holds */
bool ck_parse_int(const char *s, int64_t min, int64_t max, int64_t *out); /* only from min to max */

/* ---- Numbers as text. Exactly the standard functions' results, only faster. ---- */

double ck_strtod(const char *s, char **end);  /* strtod; end may be NULL */
double ck_scale10(uint64_t m, int e);         /* m * 10^e rounded correctly; e from -27 to 27 */
int ck_int_text(int64_t v, char out[21]);     /* "%lld"; returns the length */
int ck_fixed_text(double v, int places, char *out, size_t cap); /* snprintf(out, cap, "%.*f", places, v) */

#endif
