#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#else
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#endif
#include "base.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>

#include <psapi.h> /* after windows.h */
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach/mach.h>
#endif
#endif

/* ---------------------------------------------------------------- memory */

static void *checked(void *p, size_t n) {
    if (!p) {
        fprintf(stderr, "out of memory (%llu bytes)\n", (unsigned long long)n);
        abort();
    }
    return p;
}

void *ck_alloc(size_t n) { return checked(malloc(n ? n : 1), n); }
void *ck_calloc(size_t count, size_t size) { return checked(calloc(count ? count : 1, size ? size : 1), count * size); }
void *ck_realloc(void *p, size_t n) { return checked(realloc(p, n ? n : 1), n); }
char *ck_strdup(const char *s) { return ck_strndup(s, strlen(s)); }

static char *copy_text(char *p, const char *s, size_t n) {
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

char *ck_strndup(const char *s, size_t n) { return copy_text(ck_alloc(n + 1), s, n); }

void *ck_grow(void *v, size_t *cap, size_t need, size_t size) {
    size_t c = *cap * 2, bytes;
    if (c < 8) c = 8;
    if (c < need) c = need;
    if (__builtin_mul_overflow(c, size, &bytes)) checked(NULL, SIZE_MAX);
    v = ck_realloc(v, bytes);
    *cap = c;
    return v;
}

/* ---------------------------------------------------------------- failures */

static _Thread_local char reason[1024];
static _Thread_local char why_only[512];
static _Thread_local bool missing;

#ifdef _WIN32
/* In our own words where the app's user is likely to meet it; Windows' own text can be in any language. */
static const char *in_words(DWORD code) {
    switch (code) {
    case ERROR_FILE_NOT_FOUND: return "it isn't there";
    case ERROR_PATH_NOT_FOUND: return "its folder isn't there";
    case ERROR_ACCESS_DENIED: return "Windows doesn't allow it (it may be read-only, or need more rights)";
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return "another program is using it";
    case ERROR_FILE_EXISTS:
    case ERROR_ALREADY_EXISTS: return "that name is already taken";
    case ERROR_DISK_FULL:
    case ERROR_HANDLE_DISK_FULL: return "the disk is full";
    case ERROR_WRITE_PROTECT: return "the disk is write-protected";
    case ERROR_NOT_READY: return "the drive is empty or not connected";
    case ERROR_INVALID_NAME: return "that is not a possible name";
    case ERROR_FILENAME_EXCED_RANGE: return "the name is too long";
    case ERROR_DIRECTORY: return "it isn't a folder";
    case ERROR_DIR_NOT_EMPTY: return "the folder isn't empty";
    case ERROR_NOT_ENOUGH_MEMORY:
    case ERROR_OUTOFMEMORY: return "there isn't enough memory";
    default: return NULL;
    }
}
#else
static const char *in_words(int code) {
    switch (code) {
    case ENOENT: return "it isn't there";
    case EACCES:
    case EPERM: return "permission denied (it may be read-only, or need more rights)";
    case EBUSY:
#ifdef ETXTBSY
    case ETXTBSY:
#endif
        return "another program is using it";
    case EEXIST: return "that name is already taken";
    case ENOSPC:
#ifdef EDQUOT
    case EDQUOT:
#endif
        return "the disk is full";
    case EROFS: return "the disk is write-protected";
    case ENAMETOOLONG: return "the name is too long";
    case ENOTDIR: return "it isn't a folder";
    case EISDIR: return "it is a folder";
    case ENOTEMPTY: return "the folder isn't empty";
    case ENOMEM: return "there isn't enough memory";
    default: return NULL;
    }
}

static inline const char *err_from_int(int r, char *buf) { return r == 0 && buf[0] ? buf : NULL; }
static inline const char *err_from_ptr(const char *s, char *buf) { return (void)buf, s && *s ? s : NULL; }
static const char *errno_text(int err, char buf[256]) {
    buf[0] = '\0';
    return _Generic(strerror_r(err, buf, 256),
        char *: err_from_ptr,
        const char *: err_from_ptr,
        default: err_from_int)(strerror_r(err, buf, 256), buf);
}
#endif

/* Cut to fit at the end of a whole character. */
static void cut(char *to, size_t cap, const char *s, size_t n) {
    if (n >= cap)
        for (n = cap - 1; n && ((unsigned char)s[n] & 0xC0) == 0x80;) n--;
    memmove(to, s, n);
    to[n] = '\0';
}

/* t is all of it, from the part before why on. Frees t. */
static bool set_reason(ck_text *t, size_t why) {
    cut(reason, sizeof reason, t->p, t->len);
    cut(why_only, sizeof why_only, t->p + why, t->len - why);
    missing = false;
    ck_text_free(t);
    return false;
}

static void addv(ck_text *t, const char *fmt, va_list ap);

const char *ck_error(void) { return reason; }
const char *ck_reason(void) { return why_only; }
bool ck_missing(void) { return missing; }

bool ck_fail(const char *fmt, ...) {
    ck_text t = {0}; /* not straight into reason: it may be one of the arguments */
    va_list ap;
    va_start(ap, fmt);
    addv(&t, fmt, ap);
    va_end(ap);
    return set_reason(&t, 0);
}

bool ck_fail_why(const char *why, const char *fmt, ...) {
    ck_text t = {0};
    va_list ap;
    va_start(ap, fmt);
    addv(&t, fmt, ap);
    va_end(ap);
    ck_add(&t, ": ");
    size_t at = t.len;
    ck_add(&t, why);
    return set_reason(&t, at);
}

bool ck_fail_code(unsigned long code, const char *fmt, ...) {
    ck_text t = {0};
    va_list ap;
    va_start(ap, fmt);
    addv(&t, fmt, ap);
    va_end(ap);
#ifdef _WIN32
    const char *words = in_words(code);
    wchar_t w[512];
    DWORD n = words ? 0 : FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code, 0, w, 512, NULL);
    while (n && (w[n - 1] <= L' ' || w[n - 1] == L'.')) n--;
    ck_add(&t, ": ");
    size_t at = t.len;
    if (words) {
        ck_add(&t, words);
    } else if (n) {
        w[n] = 0;
        char *s = ck_narrow(w);
        ck_addf(&t, "%s (Windows error %lu)", s, code);
        free(s);
    } else {
        ck_addf(&t, "Windows error %lu", code);
    }
    set_reason(&t, at);
    missing = code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
#else
    int err = (int)code;
    const char *words = in_words(err);
    char buf[256];
    const char *sys = words ? NULL : errno_text(err, buf);
    ck_add(&t, ": ");
    size_t at = t.len;
    if (words) {
        ck_add(&t, words);
    } else if (sys) {
        size_t n = strlen(sys);
        while (n && ((unsigned char)sys[n - 1] <= ' ' || sys[n - 1] == '.')) n--;
        ck_addf(&t, "%.*s (error %lu)", (int)n, sys, code);
    } else {
        ck_addf(&t, "error %lu", code);
    }
    set_reason(&t, at);
    missing = err == ENOENT;
#endif
    return false;
}

/* ---------------------------------------------------------------- arena */

struct ck_block {
    ck_block *next;
    size_t size; /* of the part after this header, which is 16 bytes itself */
};
_Static_assert(sizeof(ck_block) == 16, "what follows a block must stay aligned to 16");

#define ARENA_FIRST ((size_t)64 << 10)
#define ARENA_LARGEST ((size_t)1 << 20)

void *ck_arena_more(ck_arena *a, size_t n) {
    if (n > SIZE_MAX - 64) checked(NULL, n);
#ifdef CKIT_CHECK_MEMORY /* every piece on its own, so writing past its end is noticed (at and end stay NULL) */
    ck_block *one = ck_alloc(sizeof *one + n);
    *one = (ck_block){a->blocks, n};
    a->blocks = one;
    return one + 1;
#endif
    n = (n + 15) & ~(size_t)15;
    size_t size = a->blocks ? a->blocks->size * 2 : ARENA_FIRST;
    if (size > ARENA_LARGEST) size = ARENA_LARGEST;
    bool own = a->blocks && n > size / 4; /* a large piece gets its own block, and the current one stays in use */
    if (own || size < n) size = n;
    ck_block *b = ck_alloc(sizeof *b + size);
    b->size = size;
    char *p = (char *)(b + 1);
    if (own) {
        b->next = a->blocks->next;
        a->blocks->next = b;
    } else {
        b->next = a->blocks;
        a->blocks = b;
        a->at = p + n;
        a->end = p + size;
    }
    return p;
}

char *ck_arena_strndup(ck_arena *a, const char *s, size_t n) { return copy_text(ck_arena_alloc(a, n + 1), s, n); }
char *ck_arena_strdup(ck_arena *a, const char *s) { return ck_arena_strndup(a, s, strlen(s)); }

static void free_blocks(ck_block *b) {
    while (b) {
        ck_block *next = b->next;
        free(b);
        b = next;
    }
}

void ck_arena_reset(ck_arena *a) {
    if (!a->blocks) return;
#ifdef CKIT_CHECK_MEMORY
    ck_arena_free(a);
    return;
#endif
    free_blocks(a->blocks->next);
    a->blocks->next = NULL;
    a->at = (char *)(a->blocks + 1);
    a->end = a->at + a->blocks->size;
}

void ck_arena_free(ck_arena *a) {
    free_blocks(a->blocks);
    *a = (ck_arena){0};
}

/* ---------------------------------------------------------------- text */

void ck_reserve(ck_text *t, size_t extra) {
    if (extra < t->cap - t->len) return; /* room for the NUL too; false while cap is 0 */
    if (extra > SIZE_MAX - t->len - 1) checked(NULL, extra);
    t->p = ck_grow(t->p, &t->cap, t->len + extra + 1 < 32 ? 32 : t->len + extra + 1, 1);
    t->p[t->len] = '\0';
}

void ck_addn(ck_text *t, const char *s, size_t n) {
    uintptr_t off = (uintptr_t)s - (uintptr_t)t->p;
    bool inside = t->p && off <= t->len;
    ck_reserve(t, n);
    if (n) memcpy(t->p + t->len, inside ? t->p + off : s, n);
    t->len += n;
    t->p[t->len] = '\0';
}

void ck_add(ck_text *t, const char *s) { ck_addn(t, s, strlen(s)); }

void ck_addc(ck_text *t, char c) {
    ck_reserve(t, 1);
    t->p[t->len++] = c;
    t->p[t->len] = '\0';
}

static void addv(ck_text *t, const char *fmt, va_list ap) {
    va_list again;
    va_copy(again, ap);
    ck_reserve(t, 64); /* usually enough, so it is formatted only once */
    size_t room = t->cap - t->len;
    int n = vsnprintf(t->p + t->len, room, fmt, ap);
    if (n > 0 && (size_t)n >= room) {
        ck_reserve(t, (size_t)n);
        vsnprintf(t->p + t->len, (size_t)n + 1, fmt, again);
    }
    if (n > 0) t->len += (size_t)n;
    t->p[t->len] = '\0';
    va_end(again);
}

void ck_addf(ck_text *t, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    addv(t, fmt, ap);
    va_end(ap);
}

char *ck_format(const char *fmt, ...) {
    ck_text t = {0};
    va_list ap;
    va_start(ap, fmt);
    addv(&t, fmt, ap);
    va_end(ap);
    return t.p;
}

void ck_add_int(ck_text *t, int64_t v) {
    ck_reserve(t, 20);
    t->len += (size_t)ck_int_text(v, t->p + t->len);
}

void ck_add_fixed(ck_text *t, double v, int places) {
    ck_reserve(t, 32);
    size_t room = t->cap - t->len;
    int n = ck_fixed_text(v, places, t->p + t->len, room);
    if ((size_t)n >= room) {
        ck_reserve(t, (size_t)n);
        ck_fixed_text(v, places, t->p + t->len, (size_t)n + 1);
    }
    t->len += (size_t)n;
}

void ck_add_cp(ck_text *t, uint32_t cp) {
    char b[4];
    int n = ck_utf8_put(cp, b);
    ck_addn(t, b, (size_t)n);
}

const char *ck_cstr(const ck_text *t) { return t->p ? t->p : ""; }

char *ck_take(ck_text *t) {
    char *p = t->p ? t->p : ck_strdup("");
    *t = (ck_text){0};
    return p;
}

void ck_text_clear(ck_text *t) {
    t->len = 0;
    if (t->p) t->p[0] = '\0';
}

void ck_text_free(ck_text *t) {
    free(t->p);
    *t = (ck_text){0};
}

/* ---------------------------------------------------------------- time */

double ck_seconds(void) {
#ifdef _WIN32
    LARGE_INTEGER per_second, t;
    QueryPerformanceFrequency(&per_second);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)per_second.QuadPart;
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
#endif
}

/* ---------------------------------------------------------------- list */

void ck_list_give(ck_list *l, char *s) { CK_PUSH(l->v, l->n, l->cap, s); }
void ck_list_add(ck_list *l, const char *s) { ck_list_give(l, ck_strdup(s)); }

bool ck_list_has(const ck_list *l, const char *s) {
    for (size_t i = 0; i < l->n; i++)
        if (strcmp(l->v[i], s) == 0) return true;
    return false;
}

void ck_list_remove(ck_list *l, size_t i) {
    if (i >= l->n) return;
    free(l->v[i]);
    l->n--;
    memmove(l->v + i, l->v + i + 1, (l->n - i) * sizeof *l->v);
}

void ck_list_free(ck_list *l) {
    for (size_t i = 0; i < l->n; i++) free(l->v[i]);
    free(l->v);
    *l = (ck_list){0};
}

bool ck_starts(const char *s, const char *with) { return strncmp(s, with, strlen(with)) == 0; }

bool ck_ends(const char *s, const char *with) {
    size_t a = strlen(s), b = strlen(with);
    return a >= b && memcmp(s + a - b, with, b) == 0;
}

void ck_split(ck_list *out, const char *s, const char *sep) {
    size_t n = strlen(sep);
    for (const char *e; n && (e = strstr(s, sep)); s = e + n) ck_list_give(out, ck_strndup(s, (size_t)(e - s)));
    ck_list_add(out, s);
}

void ck_split_lines(ck_list *out, const char *s) {
    while (*s) {
        size_t n = strcspn(s, "\n");
        ck_list_give(out, ck_strndup(s, n && s[n - 1] == '\r' ? n - 1 : n));
        s += n + (s[n] != '\0');
    }
}

char *ck_join_list(const ck_list *l, const char *sep) {
    ck_text t = {0};
    ck_reserve(&t, 0); /* "" for an empty list, not NULL */
    for (size_t i = 0; i < l->n; i++) {
        if (i) ck_add(&t, sep);
        ck_add(&t, l->v[i]);
    }
    return ck_take(&t);
}

static bool blank(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

char *ck_trim(const char *s) {
    while (blank(*s)) s++;
    size_t n = strlen(s);
    while (n && blank(s[n - 1])) n--;
    return ck_strndup(s, n);
}

char *ck_replace(const char *s, const char *what, const char *with) {
    size_t n = strlen(what);
    if (!n) return ck_strdup(s);
    ck_text t = {0};
    ck_reserve(&t, strlen(s));
    for (const char *e; (e = strstr(s, what)); s = e + n) ck_addn(&t, s, (size_t)(e - s)), ck_add(&t, with);
    ck_add(&t, s);
    return ck_take(&t);
}

/* out holds the first cap - 1 bytes of something longer: end it before the character that was cut in two. */
static bool cut_short(char *out, size_t cap) {
    if (!cap) return ck_fail("The text needs a buffer, and got none");
    size_t n = cap - 1;
    while (n && ((unsigned char)out[n] & 0xC0) == 0x80) n--; /* out[n] is the first byte that did not fit, or part of its character */
    out[n] = '\0';
    return ck_fail("\"%.40s...\" does not fit in %zu bytes", out, cap);
}

bool ck_fmt(char *out, size_t cap, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char *all = NULL;
    int n = vsnprintf(out, cap, fmt, ap);
    va_end(ap);
    if (n >= 0 && (size_t)n < cap) return true;
    if (n < 0) { /* a broken format */
        if (cap) out[0] = '\0';
        return ck_fail("Could not write the text \"%s\"", fmt);
    }
    /* the byte after the cut decides whether a character was halved, and vsnprintf did not keep it: write it all once more */
    all = ck_alloc((size_t)n + 1);
    va_start(ap, fmt);
    vsnprintf(all, (size_t)n + 1, fmt, ap);
    va_end(ap);
    if (cap) memcpy(out, all, cap);
    free(all);
    return cut_short(out, cap);
}

bool ck_copy(char *out, size_t cap, const char *s) {
    size_t n = strlen(s);
    if (n < cap) return memcpy(out, s, n + 1), true;
    if (cap) memcpy(out, s, cap);
    return cut_short(out, cap);
}

/* ---------------------------------------------------------------- UTF-8 */

int ck_utf8_put(uint32_t cp, char out[4]) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) cp = CK_BAD_CHAR;
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    int n = cp < 0x800 ? 2 : cp < 0x10000 ? 3 : 4;
    for (int i = n - 1; i > 0; i--, cp >>= 6) out[i] = (char)(0x80 | (cp & 0x3F));
    out[0] = (char)((0xF00 >> n & 0xFF) | cp); /* C0, E0 or F0 */
    return n;
}

uint32_t ck_utf8_next(const char **s) {
    const unsigned char *p = (const unsigned char *)*s;
    uint32_t c = *p;
    if (c < 0x80) {
        *s += c != 0;
        return c;
    }
    int n = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 0;
    uint32_t cp = c & (0x3Fu >> n);
    for (int i = 1; i <= n; i++) {
        if ((p[i] & 0xC0) != 0x80) n = 0; /* a NUL ends up here too, so it never reads past the end */
        else cp = cp << 6 | (p[i] & 0x3F);
    }
    if (n == 0 || (n == 2 && (cp < 0x800 || (cp >= 0xD800 && cp < 0xE000))) || (n == 3 && (cp < 0x10000 || cp > 0x10FFFF))) {
        *s += 1;
        return CK_BAD_CHAR;
    }
    *s += n + 1;
    return cp;
}

uint32_t ck_utf8_next_n(const char **s, const char *end) {
    size_t left = (size_t)(end - *s);
    if (left >= 4) {
        if (**s) return ck_utf8_next(s);
        ++*s;
        return 0;
    }
    char last[5] = {0}; /* so that a character cut off by the end meets a NUL, as in any text */
    memcpy(last, *s, left);
    const char *p = last;
    uint32_t c = ck_utf8_next(&p);
    *s += p > last ? p - last : left > 0;
    return c;
}

size_t ck_utf8_count(const char *s) {
    size_t n = 0;
    for (; *s; s++) n += ((unsigned char)*s & 0xC0) != 0x80;
    return n;
}

#ifdef _WIN32
wchar_t *ck_wide(const char *s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s, -1, NULL, 0);
    wchar_t *w = ck_calloc((size_t)(n > 0 ? n : 1), sizeof *w);
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, s, -1, w, n);
    return w;
}

char *ck_narrow(const wchar_t *w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, NULL, 0, NULL, NULL);
    char *s = ck_calloc((size_t)(n > 0 ? n : 1), 1);
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w, -1, s, n, NULL, NULL);
    return s;
}

/* Windows refuses paths over 260 characters (folders over 248) unless they are full and start with \\?\ */
wchar_t *ck_wide_path(const char *path) {
    wchar_t *w = ck_wide(path);
    DWORD n = GetFullPathNameW(w, 0, NULL, NULL);
    if (n < 240 || wcsncmp(w, L"\\\\?\\", 4) == 0 || wcsncmp(w, L"\\\\.\\", 4) == 0) return w;
    wchar_t *full = ck_alloc(((size_t)n + 8) * sizeof *full), *at = full + 8; /* room for \\?\UNC\ before it */
    DWORD got = GetFullPathNameW(w, n, at, NULL);
    if (!got || got >= n) {
        free(full);
        return w;
    }
    free(w);
    bool share = at[0] == L'\\' && at[1] == L'\\';
    size_t skip = share ? 2 : 0, pre = share ? 8 : 4;
    memmove(full + pre, at + skip, ((size_t)got - skip + 1) * sizeof *full);
    memcpy(full, share ? L"\\\\?\\UNC\\" : L"\\\\?\\", pre * sizeof *full);
    return full;
}

/* ---------------------------------------------------------------- files */

FILE *ck_fopen(const char *path, const char *mode) {
    wchar_t *w = ck_wide_path(path), *m = ck_wide(mode);
    FILE *f = _wfopen(w, m);
    unsigned long code = f ? 0 : _doserrno;
    free(w);
    free(m);
    if (!f) ck_fail_code(code, "Can't open %s", path);
    return f;
}

/* Size, times and attributes; 0, or why not. Windows answers for a link itself, whose size is 0: so a link is opened,
   which follows it. What can't be opened (the app aliases in WindowsApps) is taken as it is. ck_file_time uses this too. */
DWORD ck_facts_(const char *path, WIN32_FILE_ATTRIBUTE_DATA *d);
DWORD ck_facts_(const char *path, WIN32_FILE_ATTRIBUTE_DATA *d) {
    wchar_t *w = ck_wide_path(path);
    DWORD code = GetFileAttributesExW(w, GetFileExInfoStandard, d) ? 0 : GetLastError();
    if (!code && (d->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
        HANDLE h = CreateFileW(w, FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                               OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL); /* the flag: folders too */
        BY_HANDLE_FILE_INFORMATION i;
        if (h == INVALID_HANDLE_VALUE) {
            DWORD why = GetLastError();
            if (why == ERROR_FILE_NOT_FOUND || why == ERROR_PATH_NOT_FOUND) code = why; /* it leads nowhere */
        } else {
            if (GetFileInformationByHandle(h, &i))
                *d = (WIN32_FILE_ATTRIBUTE_DATA){i.dwFileAttributes, i.ftCreationTime, i.ftLastAccessTime, i.ftLastWriteTime, i.nFileSizeHigh, i.nFileSizeLow};
            CloseHandle(h);
        }
    }
    free(w);
    return code;
}

static DWORD attributes(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    return ck_facts_(path, &d) ? INVALID_FILE_ATTRIBUTES : d.dwFileAttributes;
}

bool ck_is_file(const char *path) { return !(attributes(path) & FILE_ATTRIBUTE_DIRECTORY); } /* "none" has every bit set */

static bool dir_bit(DWORD a) { return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
bool ck_is_dir(const char *path) { return dir_bit(attributes(path)); }

/* Windows says "access denied" when a folder is used as a file. */
static bool file_failed(DWORD code, const char *verb, const char *path) {
    if (code == ERROR_ACCESS_DENIED && ck_is_dir(path)) return ck_fail_why("it is a folder", "Can't %s %s", verb, path);
    return ck_fail_code(code, "Can't %s %s", verb, path);
}

int64_t ck_file_size(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    DWORD code = ck_facts_(path, &d);
    if (!code && (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) code = ERROR_ACCESS_DENIED;
    if (code) {
        file_failed(code, "read", path);
        return -1;
    }
    return (int64_t)((uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow);
}

void ck_memory_now(size_t *now, size_t *peak) {
    PROCESS_MEMORY_COUNTERS m = {.cb = sizeof m};
    K32GetProcessMemoryInfo(GetCurrentProcess(), &m, sizeof m); /* can't fail for ourselves */
    if (now) *now = m.WorkingSetSize;
    if (peak) *peak = m.PeakWorkingSetSize;
}

/* Opening a file past the cache makes Windows drop the pages it has of it, unless they are in use. */
bool ck_file_uncache(const char *path) {
    wchar_t *w = ck_wide_path(path);
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                           FILE_FLAG_NO_BUFFERING, NULL);
    DWORD code = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    free(w);
    if (code) return file_failed(code, "open", path);
    CloseHandle(h);
    return true;
}

bool ck_remove(const char *path) {
    wchar_t *w = ck_wide_path(path);
    DWORD code = DeleteFileW(w) ? 0 : GetLastError();
    free(w);
    return !code || file_failed(code, "delete", path);
}

bool ck_copy_file(const char *from, const char *to) {
    wchar_t *a = ck_wide_path(from), *b = ck_wide_path(to);
    DWORD code = CopyFileW(a, b, FALSE) ? 0 : GetLastError();
    free(a);
    free(b);
    return !code || ck_fail_code(code, "Can't copy %s to %s", from, to);
}

/* 0, or why not */
static DWORD make_dirs(wchar_t *w) {
    if (CreateDirectoryW(w, NULL)) return 0;
    DWORD code = GetLastError();
    if (code != ERROR_PATH_NOT_FOUND) return dir_bit(GetFileAttributesW(w)) ? 0 : code;
    size_t n = wcslen(w);
    while (n && (w[n - 1] == L'\\' || w[n - 1] == L'/')) n--;
    while (n && w[n - 1] != L'\\' && w[n - 1] != L'/') n--;
    while (n && (w[n - 1] == L'\\' || w[n - 1] == L'/')) n--;
    if (!n) return code;
    wchar_t c = w[n];
    w[n] = 0;
    DWORD up = make_dirs(w);
    w[n] = c;
    if (up) return up;
    if (CreateDirectoryW(w, NULL)) return 0;
    code = GetLastError();
    return dir_bit(GetFileAttributesW(w)) ? 0 : code;
}

bool ck_make_dirs(const char *path) {
    if (!path[0]) return true;
    wchar_t *w = ck_wide_path(path);
    DWORD code = make_dirs(w);
    free(w);
    return !code || ck_fail_code(code, "Can't make the folder %s", path);
}

#define PIECE ((size_t)1 << 30) /* ReadFile and WriteFile count in 32 bits */

char *ck_read_file(const char *path, size_t *len) { return ck_read_file_max(path, SIZE_MAX - 1, len); }

char *ck_read_file_max(const char *path, size_t max, size_t *len) {
    wchar_t *w = ck_wide_path(path);
    HANDLE h = CreateFileW(w, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL,
                           OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, NULL);
    DWORD code = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    free(w);
    if (code) {
        file_failed(code, "open", path);
        return NULL;
    }
    LARGE_INTEGER li;
    char *buf = NULL;
    size_t size = 0, got = 0;
    if (!GetFileSizeEx(h, &li)) {
        code = GetLastError();
    } else if ((uint64_t)li.QuadPart > max) {
        CloseHandle(h);
        char why[80];
        bool mb = max >= 1000000; /* a limit in whole MiB, which people call MB, should look like one */
        snprintf(why, sizeof why, mb ? "it is larger than %.4g MB" : "it is larger than %.0f bytes", mb ? (double)max / 1048576 : (double)max);
        ck_fail_why(why, "Can't read %s", path);
        return NULL;
    } else {
        size = (size_t)li.QuadPart;
        if (!(buf = malloc(size + 1))) code = ERROR_NOT_ENOUGH_MEMORY; /* a huge file is an error to report, not a reason to stop */
    }
    while (!code && got < size) {
        DWORD n = 0;
        if (!ReadFile(h, buf + got, (DWORD)(size - got < PIECE ? size - got : PIECE), &n, NULL)) code = GetLastError();
        else if (!n) break; /* it became shorter since we asked */
        got += n;
    }
    CloseHandle(h);
    if (code) {
        free(buf);
        ck_fail_code(code, "Can't read %s", path);
        return NULL;
    }
    buf[got] = '\0';
    if (len) *len = got;
    return buf;
}

/* 0, or why not */
static DWORD write_all(const wchar_t *w, const void *data, size_t len, bool to_disk) {
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return GetLastError();
    DWORD code = 0;
    for (size_t put = 0; !code && put < len;) {
        DWORD n = 0;
        if (!WriteFile(h, (const char *)data + put, (DWORD)(len - put < PIECE ? len - put : PIECE), &n, NULL)) code = GetLastError();
        else if (!n) code = ERROR_DISK_FULL;
        put += n;
    }
    if (!code && to_disk && !FlushFileBuffers(h)) code = GetLastError();
    if (!CloseHandle(h) && !code) code = GetLastError();
    return code;
}

bool ck_write_file(const char *path, const void *data, size_t len) {
    wchar_t *w = ck_wide_path(path);
    DWORD code = write_all(w, data, len, false);
    free(w);
    return !code || file_failed(code, "write", path);
}

bool ck_replace_file(const char *path, const void *data, size_t len) {
    char *tmp = ck_format("%s.tmp", path);
    wchar_t *from = ck_wide_path(tmp), *to = ck_wide_path(path);
    DWORD code = write_all(from, data, len, true);
    if (!code && !MoveFileExW(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) code = GetLastError();
    if (code) DeleteFileW(from);
    free(tmp);
    free(from);
    free(to);
    return !code || file_failed(code, "write", path);
}
#else
wchar_t *ck_wide(const char *s) {
    size_t cap = strlen(s) + 1, n = 0;
    wchar_t *w = ck_alloc(cap * sizeof *w);
    const char *p = s;
    for (uint32_t cp; (cp = ck_utf8_next(&p)) != 0;) {
        if (n + 2 >= cap) w = ck_realloc(w, (cap = cap * 2 + 2) * sizeof *w);
        if (sizeof(wchar_t) == 2 && cp > 0xFFFF) {
            cp -= 0x10000;
            w[n++] = (wchar_t)(0xD800 | (cp >> 10));
            w[n++] = (wchar_t)(0xDC00 | (cp & 0x3FF));
        } else {
            w[n++] = (wchar_t)cp;
        }
    }
    w[n] = 0;
    return w;
}

char *ck_narrow(const wchar_t *w) {
    ck_text t = {0};
    ck_reserve(&t, 0);
    for (; *w; w++) {
        uint32_t cp = (uint32_t)*w;
        if (sizeof(wchar_t) == 2 && cp >= 0xD800 && cp <= 0xDBFF && w[1] >= 0xDC00 && w[1] <= 0xDFFF) {
            cp = 0x10000 + ((cp - 0xD800) << 10) + ((uint32_t)w[1] - 0xDC00);
            w++;
        }
        ck_add_cp(&t, cp);
    }
    return ck_take(&t);
}

wchar_t *ck_wide_path(const char *path) { return ck_wide(path); }

/* ---------------------------------------------------------------- files */

static bool file_failed(int code, const char *verb, const char *path) {
    if ((code == EISDIR || code == EPERM) && ck_is_dir(path)) return ck_fail_why("it is a folder", "Can't %s %s", verb, path);
    return ck_fail_code((unsigned long)code, "Can't %s %s", verb, path);
}

FILE *ck_fopen(const char *path, const char *mode) {
    FILE *f = fopen(path, mode);
    if (!f) ck_fail_code((unsigned long)errno, "Can't open %s", path);
    return f;
}

bool ck_is_file(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && !S_ISDIR(st.st_mode);
}

bool ck_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

int64_t ck_file_size(const char *path) {
    struct stat st;
    if (stat(path, &st) != 0) {
        file_failed(errno, "read", path);
        return -1;
    }
    if (S_ISDIR(st.st_mode)) {
        file_failed(EISDIR, "read", path);
        return -1;
    }
    return (int64_t)st.st_size;
}

void ck_memory_now(size_t *now, size_t *peak) {
    size_t cur = 0, hi = 0;
#ifdef __APPLE__
    struct mach_task_basic_info info;
    mach_msg_type_number_t count = MACH_TASK_BASIC_INFO_COUNT;
    if (task_info(mach_task_self(), MACH_TASK_BASIC_INFO, (task_info_t)&info, &count) == KERN_SUCCESS) {
        cur = (size_t)info.resident_size;
        hi = (size_t)info.resident_size_max;
    }
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0 && (size_t)ru.ru_maxrss > hi) hi = (size_t)ru.ru_maxrss;
#else
    FILE *f = fopen("/proc/self/statm", "r");
    if (f) {
        unsigned long long size_p = 0, res_p = 0;
        if (fscanf(f, "%llu %llu", &size_p, &res_p) == 2) {
            long ps = sysconf(_SC_PAGESIZE);
            if (ps > 0) cur = (size_t)res_p * (size_t)ps;
        }
        fclose(f);
    }
    f = fopen("/proc/self/status", "r");
    if (f) {
        char line[256];
        while (fgets(line, sizeof line, f)) {
            unsigned long long kb = 0;
            if (!cur && strncmp(line, "VmRSS:", 6) == 0 && sscanf(line + 6, "%llu", &kb) == 1) cur = (size_t)kb * 1024;
            else if (strncmp(line, "VmHWM:", 6) == 0 && sscanf(line + 6, "%llu", &kb) == 1) hi = (size_t)kb * 1024;
        }
        fclose(f);
    }
    struct rusage ru;
    if (getrusage(RUSAGE_SELF, &ru) == 0) {
        size_t r = (size_t)ru.ru_maxrss * 1024;
        if (r > hi) hi = r;
    }
#endif
    static size_t seen_peak;
    if (cur > hi) hi = cur;
    size_t prev = __atomic_load_n(&seen_peak, __ATOMIC_RELAXED);
    while (hi > prev && !__atomic_compare_exchange_n(&seen_peak, &prev, hi, true, __ATOMIC_RELAXED, __ATOMIC_RELAXED)) {}
    if (prev > hi) hi = prev;
    if (!cur) cur = hi;
    if (now) *now = cur;
    if (peak) *peak = hi;
}

bool ck_file_uncache(const char *path) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return file_failed(errno, "open", path);
    struct stat st;
    if (fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {
        close(fd);
        return file_failed(EISDIR, "open", path);
    }
#if defined(POSIX_FADV_DONTNEED) && !defined(__APPLE__)
    (void)posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
#elif defined(F_NOCACHE)
    (void)fcntl(fd, F_NOCACHE, 1);
#endif
    close(fd);
    return true;
}

bool ck_remove(const char *path) {
    if (unlink(path) == 0) return true;
    return file_failed(errno, "delete", path);
}

static int write_fd(int fd, const void *data, size_t len) {
    const char *p = data;
    for (size_t put = 0; put < len;) {
        ssize_t n = write(fd, p + put, len - put);
        if (n < 0) {
            if (errno == EINTR) continue;
            return errno;
        }
        if (n == 0) return ENOSPC;
        put += (size_t)n;
    }
    return 0;
}

bool ck_copy_file(const char *from, const char *to) {
    int in = open(from, O_RDONLY);
    if (in < 0) return ck_fail_code((unsigned long)errno, "Can't copy %s to %s", from, to);
    struct stat st;
    if (fstat(in, &st) != 0) {
        int err = errno;
        close(in);
        return ck_fail_code((unsigned long)err, "Can't copy %s to %s", from, to);
    }
    if (S_ISDIR(st.st_mode)) {
        close(in);
        return ck_fail_code(EISDIR, "Can't copy %s to %s", from, to);
    }
    mode_t mode = st.st_mode & 0777;
    if (!mode) mode = 0644;
    int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, mode);
    if (out < 0) {
        int err = errno;
        close(in);
        return ck_fail_code((unsigned long)err, "Can't copy %s to %s", from, to);
    }
    char buf[65536];
    int err = 0;
    for (;;) {
        ssize_t n = read(in, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) continue;
            err = errno;
            break;
        }
        if (n == 0) break;
        if ((err = write_fd(out, buf, (size_t)n)) != 0) break;
    }
    if (close(out) != 0 && !err) err = errno;
    close(in);
    return !err || ck_fail_code((unsigned long)err, "Can't copy %s to %s", from, to);
}

static int make_dirs_posix(char *p) {
    if (mkdir(p, 0755) == 0) return 0;
    int code = errno;
    if (code != ENOENT) return ck_is_dir(p) ? 0 : code;
    size_t n = strlen(p);
    while (n && p[n - 1] == '/') n--;
    while (n && p[n - 1] != '/') n--;
    while (n && p[n - 1] == '/') n--;
    if (!n) return code;
    char c = p[n];
    p[n] = '\0';
    int up = make_dirs_posix(p);
    p[n] = c;
    if (up) return up;
    if (mkdir(p, 0755) == 0) return 0;
    code = errno;
    return ck_is_dir(p) ? 0 : code;
}

bool ck_make_dirs(const char *path) {
    if (!path[0]) return true;
    char *p = ck_strdup(path);
    size_t n = strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = '\0';
    int code = make_dirs_posix(p);
    free(p);
    return !code || ck_fail_code((unsigned long)code, "Can't make the folder %s", path);
}

char *ck_read_file(const char *path, size_t *len) { return ck_read_file_max(path, SIZE_MAX - 1, len); }

char *ck_read_file_max(const char *path, size_t max, size_t *len) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        file_failed(errno, "open", path);
        return NULL;
    }
    struct stat st;
    int code = fstat(fd, &st) == 0 ? 0 : errno;
    if (!code && S_ISDIR(st.st_mode)) {
        close(fd);
        file_failed(EISDIR, "open", path);
        return NULL;
    }
    char *buf = NULL;
    size_t size = 0, got = 0;
    if (!code && (uint64_t)st.st_size > max) {
        close(fd);
        char why[80];
        bool mb = max >= 1000000;
        snprintf(why, sizeof why, mb ? "it is larger than %.4g MB" : "it is larger than %.0f bytes", mb ? (double)max / 1048576 : (double)max);
        ck_fail_why(why, "Can't read %s", path);
        return NULL;
    }
    if (!code) {
        size = (size_t)st.st_size;
        if (!(buf = malloc(size + 1))) code = ENOMEM;
    }
    while (!code && got < size) {
        ssize_t n = read(fd, buf + got, size - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            code = errno;
        } else if (n == 0) {
            break;
        } else {
            got += (size_t)n;
        }
    }
    close(fd);
    if (code) {
        free(buf);
        ck_fail_code((unsigned long)code, "Can't read %s", path);
        return NULL;
    }
    buf[got] = '\0';
    if (len) *len = got;
    return buf;
}

static int write_all_posix(const char *path, const void *data, size_t len, bool to_disk) {
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0) return errno;
    int code = write_fd(fd, data, len);
    if (!code && to_disk && fsync(fd) != 0 && errno != EINVAL && errno != EROFS) code = errno;
    if (close(fd) != 0 && !code) code = errno;
    return code;
}

bool ck_write_file(const char *path, const void *data, size_t len) {
    int code = write_all_posix(path, data, len, false);
    return !code || file_failed(code, "write", path);
}

bool ck_replace_file(const char *path, const void *data, size_t len) {
    if (ck_is_dir(path)) return file_failed(EISDIR, "write", path);
    char *tmp = ck_format("%s.tmp", path);
    int code = write_all_posix(tmp, data, len, true);
    if (!code && rename(tmp, path) != 0) code = errno;
    if (code) unlink(tmp);
    free(tmp);
    return !code || file_failed(code, "write", path);
}
#endif

/* ---------------------------------------------------------------- numbers */

__extension__ typedef unsigned __int128 u128;

static const uint64_t pow5[28] = {
    1ull, 5ull, 25ull, 125ull, 625ull, 3125ull, 15625ull, 78125ull, 390625ull, 1953125ull, 9765625ull, 48828125ull,
    244140625ull, 1220703125ull, 6103515625ull, 30517578125ull, 152587890625ull, 762939453125ull, 3814697265625ull,
    19073486328125ull, 95367431640625ull, 476837158203125ull, 2384185791015625ull, 11920928955078125ull,
    59604644775390625ull, 298023223876953125ull, 1490116119384765625ull, 7450580596923828125ull};

/* Splitting 10^e into 5^e and 2^e keeps everything in
   128-bit whole numbers. What falls off the end is remembered in the lowest bit, so the one rounding is exact. */
double ck_scale10(uint64_t m, int e) {
    static const double p10[] = {1,    1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
                                 1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};
    if (m <= 1ull << 53 && e >= -22 && e <= 22) return e < 0 ? (double)m / p10[-e] : (double)m * p10[e];
    uint64_t q;
    int two = e; /* the result is q * 2^two */
    if (e < 0) {
        int a = __builtin_clzll(m), b = __builtin_clzll(pow5[-e]);
        uint64_t d = pow5[-e] << b;
        u128 n = (u128)(m << a) << 63;
        q = (uint64_t)(n / d);
        q |= (uint64_t)n != q * d;
        two += b - a - 63;
    } else {
        u128 n = (u128)m * pow5[e];
        uint64_t high = (uint64_t)(n >> 64);
        int s = high ? 64 - __builtin_clzll(high) : 0;
        q = (uint64_t)(n >> s);
        q |= s && (n & (((u128)1 << s) - 1)) != 0;
        two += s;
    }
    uint64_t bits = (uint64_t)(1023 + two) << 52;
    double f;
    memcpy(&f, &bits, 8);
    return (double)q * f;
}

double ck_strtod(const char *s, char **end) {
    const char *p = s;
    while (*p == ' ' || (*p >= '\t' && *p <= '\r')) p++;
    bool neg = *p == '-';
    p += neg || *p == '+';
    const char *first = p;
    uint64_t m = 0;
    int64_t e = 0;
    unsigned d;
    while (*p == '0') p++;
    const char *from = p; /* significant digits start here, or after the zeros behind the point */
    for (; (d = (unsigned)(*p - '0')) < 10; p++) m = m * 10 + d;
    ptrdiff_t digits = p - from;
    bool any = p != first;
    if (*p == '.') {
        const char *point = ++p;
        if (!digits)
            while (*p == '0') p++;
        from = p;
        for (; (d = (unsigned)(*p - '0')) < 10; p++) m = m * 10 + d;
        digits += p - from;
        any |= p != point;
        e = point - p;
    }
    if (!any || digits > 19 || *p == 'x' || *p == 'X') return strtod(s, end); /* inf, nan, hex, or very long */
    if (*p == 'e' || *p == 'E') {
        const char *q = p + 1;
        bool minus = *q == '-';
        q += minus || *q == '+';
        if ((unsigned)(*q - '0') < 10) {
            int64_t x = 0;
            for (; (d = (unsigned)(*q - '0')) < 10; q++)
                if (x < 100000) x = x * 10 + d;
            e += minus ? -x : x;
            p = q;
        }
    }
    double v = 0;
    if (m) {
        if (e < -27 || e > 27) return strtod(s, end);
        v = ck_scale10(m, (int)e);
    }
    if (end) *end = (char *)p;
    return neg ? -v : v;
}

static bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

/* Where the number starts, or NULL if this can't be one. */
static const char *number_start(const char *s) {
    while (is_space(*s)) s++;
    const char *p = s + (*s == '-' || *s == '+');
    return (unsigned)(p[*p == '.'] - '0') < 10 ? s : NULL;
}

static bool only_spaces(const char *s) {
    while (is_space(*s)) s++;
    return !*s;
}

static bool no_number(const char *s, const char *kind) {
    if (only_spaces(s)) return ck_fail("There should be a %s, but it is empty", kind);
    return ck_fail("\"%.60s\" is not a %s", s, kind);
}

bool ck_parse_num(const char *s, double *out) {
    const char *p = number_start(s), *digits = p ? p + (*p == '-' || *p == '+') : NULL;
    char *end;
    if (!p || (digits[0] == '0' && (digits[1] | 32) == 'x')) return no_number(s, "number");
    double v = ck_strtod(p, &end);
    if (!only_spaces(end)) return no_number(s, "number");
    if (v - v != 0) return ck_fail("\"%.60s\" is too large", s);
    *out = v;
    return true;
}

bool ck_parse_int(const char *s, int64_t min, int64_t max, int64_t *out) {
    const char *p = number_start(s);
    bool neg = p && *p == '-', over = false;
    uint64_t v = 0;
    unsigned d;
    if (p) p += neg || *p == '+';
    if (!p || *p == '.') return no_number(s, "whole number");
    for (; (d = (unsigned)(*p - '0')) < 10; p++) {
        bool mul_over = __builtin_mul_overflow(v, 10, &v);
        bool add_over = __builtin_add_overflow(v, d, &v);
        over = over || mul_over || add_over;
    }
    if (!only_spaces(p)) return no_number(s, "whole number");
    over |= v > (uint64_t)INT64_MAX + neg;
    int64_t x = over ? 0 : (int64_t)(neg ? 0 - v : v);
    if (over || x < min || x > max)
        return ck_fail("\"%.60s\" should be from %lld to %lld", s, (long long)min, (long long)max);
    *out = x;
    return true;
}

static const char pairs[] = "0001020304050607080910111213141516171819202122232425262728293031323334353637383940414243444546474849"
                            "5051525354555657585960616263646566676869707172737475767778798081828384858687888990919293949596979899";

/* The digits of v, written backwards from end. Returns where they start. */
static char *digits_before(char *end, uint64_t v) {
    for (; v >= 100; v /= 100) memcpy(end -= 2, pairs + v % 100 * 2, 2);
    if (v >= 10) memcpy(end -= 2, pairs + v * 2, 2);
    else *--end = (char)('0' + v);
    return end;
}

int ck_int_text(int64_t v, char out[21]) {
    char b[20], *p = digits_before(b + 20, v < 0 ? 0 - (uint64_t)v : (uint64_t)v);
    if (v < 0) *--p = '-';
    int n = (int)(b + 20 - p);
    memcpy(out, p, (size_t)n);
    out[n] = '\0';
    return n;
}

int ck_fixed_text(double v, int places, char *out, size_t cap) {
    static const uint32_t ten[] = {1, 10, 100, 1000, 10000, 100000, 1000000, 10000000, 100000000, 1000000000};
    uint64_t bits;
    memcpy(&bits, &v, 8);
    int raw = (int)(bits >> 52 & 0x7FF), s = 1075 - (raw ? raw : 1); /* |v| = m / 2^s */
    if (places < 0 || places > 9 || s < 0) return snprintf(out, cap, "%.*f", places, v); /* 2^53 and up, inf, nan */
    uint64_t m = (bits & ((1ull << 52) - 1)) | (uint64_t)(raw != 0) << 52;
    u128 n = (u128)m * ten[places], q = 0; /* under 2^83, so past 2^84 it rounds to nothing */
    if (s <= 84) {
        u128 one = (u128)1 << s, rest = n & (one - 1);
        q = n >> s;
        q += rest * 2 > one || (rest * 2 == one && (q & 1)); /* a tie goes to the even digit, like printf */
        if (q >> 64) return snprintf(out, cap, "%.*f", places, v);
    }
    char b[32], *end = b + sizeof b, *p = digits_before(end, (uint64_t)q);
    while (end - p <= places) *--p = '0';
    if (places) {
        char *point = end - places - 1;
        memmove(p - 1, p, (size_t)(point + 1 - p));
        *point = '.';
        p--;
    }
    if (bits >> 63) *--p = '-';
    size_t len = (size_t)(end - p);
    if (cap) {
        size_t k = len < cap ? len : cap - 1;
        memcpy(out, p, k);
        out[k] = '\0';
    }
    return (int)len;
}
