#ifndef _WIN32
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
#include "ckpath.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#endif

/* ---------------------------------------------------------------- pieces */

static bool slash(char c) { return c == '\\' || c == '/'; }

static unsigned upper(unsigned char c) { return c >= 'a' && c <= 'z' ? c - 32u : c; }

static bool ascii_ieq(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++)
        if (upper((unsigned char)a[i]) != upper((unsigned char)b[i])) return false;
    return true;
}

#ifdef _WIN32
static bool drive(const char *p) { return ((unsigned)(p[0] | 32) - 'a') < 26 && p[1] == ':'; }

/* How much of the start is the drive, "D:\" or "\\server\share\", which no folder is above. */
static size_t root(const char *p) {
    if (drive(p)) return slash(p[2]) ? 3 : 2;
    if (!slash(p[0])) return 0;
    if (!slash(p[1])) return 1;
    size_t n = 2;
    for (int part = 0; part < 2 && p[n]; part++) {
        while (p[n] && !slash(p[n])) n++;
        if (p[n]) n++;
    }
    return n;
}
#else
static size_t root(const char *p) { return p[0] == '/' ? 1 : 0; }
#endif

const char *ck_name(const char *path) {
    const char *name = path + root(path);
    for (const char *p = name; *p; p++)
        if (slash(*p)) name = p + 1;
    return name;
}

const char *ck_ext(const char *path) {
    const char *name = ck_name(path);
    while (*name == '.') name++;
    const char *dot = strrchr(name, '.');
    return dot ? dot : name + strlen(name);
}

char *ck_folder(const char *path) {
    size_t top = root(path), n = (size_t)(ck_name(path) - path);
    while (n > top && slash(path[n - 1])) n--;
    return ck_strndup(path, n);
}

char *ck_join(const char *folder, const char *name) {
    size_t n = strlen(folder);
#ifdef _WIN32
    if (!n || drive(name) || (slash(name[0]) && slash(name[1]))) return ck_strdup(name);
    while (slash(*name)) name++;
    return ck_format("%s%s%s", folder, slash(folder[n - 1]) || !*name ? "" : "\\", name);
#else
    if (!n || name[0] == '/') return ck_strdup(name);
    while (*name == '/') name++;
    return ck_format("%s%s%s", folder, slash(folder[n - 1]) || !*name ? "" : "/", name);
#endif
}

char *ck_with_ext(const char *path, const char *ext) {
    return ck_format("%.*s%s", (int)(ck_ext(path) - path), path, ext);
}

bool ck_has_ext(const char *path, const char *exts) {
    const char *ext = ck_ext(path);
    size_t n = strlen(ext);
    while (n) {
        exts += strspn(exts, " ");
        size_t len = strcspn(exts, " ");
        if (!len) return false;
        if (len == n && ascii_ieq(exts, ext, n)) return true;
        exts += len;
    }
    return false;
}

/* ---------------------------------------------------------------- comparing */

static bool plain(const char *s) {
    while (*s && !(*s & 0x80)) s++;
    return !*s;
}

#ifdef _WIN32
static int compare(const char *a, const char *b, bool paths) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    for (;; p++, q++) {
        if ((*p | *q) & 0x80) break;
        unsigned x = upper(*p), y = upper(*q);
        if (paths && x == '/') x = '\\';
        if (paths && y == '/') y = '\\';
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    /* Other alphabets: Windows' own table, so it agrees with the disk. Up to here both are the same plain letters. */
    wchar_t *v = ck_wide((const char *)p), *w = ck_wide((const char *)q);
    for (wchar_t *c = v; paths && *c; c++)
        if (*c == L'/') *c = L'\\';
    for (wchar_t *c = w; paths && *c; c++)
        if (*c == L'/') *c = L'\\';
    int r = CompareStringOrdinal(v, -1, w, -1, TRUE) - CSTR_EQUAL;
    free(v);
    free(w);
    return r;
}

int ck_compare_nocase(const char *a, const char *b) { return compare(a, b, false); }
bool ck_same_path(const char *a, const char *b) { return compare(a, b, true) == 0; }

const char *ck_find_nocase(const char *s, const char *what) {
    if (plain(what)) {
        for (;; s++) {
            size_t k = 0;
            while (what[k] && upper((unsigned char)s[k]) == upper((unsigned char)what[k])) k++;
            if (!what[k]) return s;
            if (!*s) return NULL;
        }
    }
    if (plain(s)) return NULL;
    wchar_t *v = ck_wide(s), *w = ck_wide(what);
    int at = FindStringOrdinal(FIND_FROMSTART, v, -1, w, -1, TRUE);
    free(v);
    free(w);
    if (at < 0) return NULL;
    while (at > 0) at -= ck_utf8_next(&s) > 0xFFFF ? 2 : 1; /* from UTF-16 units back to bytes */
    return s;
}

static char *recased(const char *s, bool up) {
    if (plain(s)) {
        char *out = ck_strdup(s);
        for (char *c = out; *c; c++)
            if (up ? *c >= 'a' && *c <= 'z' : *c >= 'A' && *c <= 'Z') *c ^= 32;
        return out;
    }
    wchar_t *w = ck_wide(s);
    int n = (int)wcslen(w); /* one unit for one unit, so it fits where it was */
    LCMapStringEx(LOCALE_NAME_INVARIANT, up ? LCMAP_UPPERCASE : LCMAP_LOWERCASE, w, n, w, n, NULL, NULL, 0);
    char *out = ck_narrow(w);
    free(w);
    return out;
}
#else
/* Simple 1-to-1 Unicode case mapping covering Latin, Greek, Cyrillic, Armenian, and Fullwidth without locale dependence. */
static uint32_t cp_upper(uint32_t c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c < 0x80) return c;
    if ((c >= 0xE0 && c <= 0xF6) || (c >= 0xF8 && c <= 0xFE)) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c == 0xB5) return 0x39C;
    if (c >= 0x101 && c <= 0x12F && (c & 1)) return c - 1;
    if (c >= 0x133 && c <= 0x137 && (c & 1)) return c - 1;
    if (c >= 0x13A && c <= 0x148 && !(c & 1)) return c - 1;
    if (c >= 0x14B && c <= 0x177 && (c & 1)) return c - 1;
    if (c >= 0x17A && c <= 0x17E && !(c & 1)) return c - 1;
    if (c >= 0x3B1 && c <= 0x3C1) return c - 32;
    if (c == 0x3C2) return 0x3A3; /* final sigma */
    if (c >= 0x3C3 && c <= 0x3CB) return c - 32;
    if (c == 0x3AC) return 0x386;
    if (c >= 0x3AD && c <= 0x3AF) return c - 37;
    if (c == 0x3CC) return 0x38C;
    if (c == 0x3CD || c == 0x3CE) return c - 63;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    if ((c >= 0x461 && c <= 0x481 && (c & 1)) || (c >= 0x48B && c <= 0x4BF && (c & 1))) return c - 1;
    if (c >= 0x4C2 && c <= 0x4CE && !(c & 1)) return c - 1;
    if (c >= 0x4D1 && c <= 0x52F && (c & 1)) return c - 1;
    if (c >= 0x561 && c <= 0x586) return c - 48;
    if (c >= 0xFF41 && c <= 0xFF5A) return c - 32;
    return c;
}

static uint32_t cp_lower(uint32_t c) {
    if (c >= 'A' && c <= 'Z') return c + 32;
    if (c < 0x80) return c;
    if ((c >= 0xC0 && c <= 0xD6) || (c >= 0xD8 && c <= 0xDE)) return c + 32;
    if (c == 0x178) return 0xFF;
    if (c >= 0x100 && c <= 0x12E && !(c & 1)) return c + 1;
    if (c >= 0x132 && c <= 0x136 && !(c & 1)) return c + 1;
    if (c >= 0x139 && c <= 0x147 && (c & 1)) return c + 1;
    if (c >= 0x14A && c <= 0x176 && !(c & 1)) return c + 1;
    if (c >= 0x179 && c <= 0x17D && (c & 1)) return c + 1;
    if (c >= 0x391 && c <= 0x3A1) return c + 32;
    if (c >= 0x3A3 && c <= 0x3AB) return c + 32;
    if (c == 0x386) return 0x3AC;
    if (c >= 0x388 && c <= 0x38A) return c + 37;
    if (c == 0x38C) return 0x3CC;
    if (c == 0x38E || c == 0x38F) return c + 63;
    if (c >= 0x410 && c <= 0x42F) return c + 32;
    if (c >= 0x400 && c <= 0x40F) return c + 80;
    if ((c >= 0x460 && c <= 0x480 && !(c & 1)) || (c >= 0x48A && c <= 0x4BE && !(c & 1))) return c + 1;
    if (c >= 0x4C1 && c <= 0x4CD && (c & 1)) return c + 1;
    if (c >= 0x4D0 && c <= 0x52E && !(c & 1)) return c + 1;
    if (c >= 0x531 && c <= 0x556) return c + 48;
    if (c >= 0xFF21 && c <= 0xFF3A) return c + 32;
    return c;
}

int ck_compare_nocase(const char *a, const char *b) {
    const unsigned char *p = (const unsigned char *)a, *q = (const unsigned char *)b;
    for (;; p++, q++) {
        if ((*p | *q) & 0x80) break;
        unsigned x = upper(*p), y = upper(*q);
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
    const char *pa = (const char *)p, *pb = (const char *)q;
    for (;;) {
        uint32_t x = cp_upper(ck_utf8_next(&pa)), y = cp_upper(ck_utf8_next(&pb));
        if (x != y) return x < y ? -1 : 1;
        if (!x) return 0;
    }
}

bool ck_same_path(const char *a, const char *b) {
    for (;; a++, b++) {
        char x = *a == '\\' ? '/' : *a, y = *b == '\\' ? '/' : *b;
        if (x != y) return false;
        if (!x) return true;
    }
}

const char *ck_find_nocase(const char *s, const char *what) {
    if (!*what) return s;
    if (plain(what)) {
        for (;; s++) {
            size_t k = 0;
            while (what[k] && upper((unsigned char)s[k]) == upper((unsigned char)what[k])) k++;
            if (!what[k]) return s;
            if (!*s) return NULL;
        }
    }
    if (plain(s)) return NULL;
    for (const char *at = s; *at;) {
        const char *a = at, *b = what;
        bool match = true;
        for (;;) {
            uint32_t wb = ck_utf8_next(&b);
            if (!wb) break;
            uint32_t wa = ck_utf8_next(&a);
            if (!wa || cp_upper(wa) != cp_upper(wb)) {
                match = false;
                break;
            }
        }
        if (match) return at;
        ck_utf8_next(&at);
    }
    return NULL;
}

static char *recased(const char *s, bool up) {
    if (plain(s)) {
        char *out = ck_strdup(s);
        for (char *c = out; *c; c++)
            if (up ? *c >= 'a' && *c <= 'z' : *c >= 'A' && *c <= 'Z') *c ^= 32;
        return out;
    }
    ck_text t = {0};
    ck_reserve(&t, strlen(s));
    for (const char *p = s; *p;) {
        uint32_t cp = ck_utf8_next(&p);
        ck_add_cp(&t, up ? cp_upper(cp) : cp_lower(cp));
    }
    return ck_take(&t);
}
#endif

char *ck_lower(const char *s) { return recased(s, false); }
char *ck_upper(const char *s) { return recased(s, true); }

/* ---------------------------------------------------------------- places */

#ifdef _WIN32
/* Text from a Windows function that says how long it is: fills w with up to n characters and returns the length,
   or the room it needs if that is not enough. 0 is a failure. */
typedef DWORD (*fill_fn)(const wchar_t *arg, DWORD n, wchar_t *w);

static char *filled(fill_fn fill, const wchar_t *arg) {
    for (DWORD cap = 512;;) {
        wchar_t *w = ck_alloc(cap * sizeof *w);
        DWORD n = fill(arg, cap, w);
        char *s = n && n < cap ? ck_narrow(w) : NULL;
        DWORD code = GetLastError();
        free(w);
        if (s || !n) {
            SetLastError(code);
            return s;
        }
        cap = n > cap ? n + 1 : cap * 2; /* GetModuleFileNameW only says that it was not enough */
    }
}

static DWORD full(const wchar_t *path, DWORD n, wchar_t *w) { return GetFullPathNameW(path, n, w, NULL); }
static DWORD exe(const wchar_t *unused, DWORD n, wchar_t *w) { return (void)unused, GetModuleFileNameW(NULL, w, n); }
static DWORD temp(const wchar_t *unused, DWORD n, wchar_t *w) { return (void)unused, GetTempPathW(n, w); }
static DWORD variable(const wchar_t *name, DWORD n, wchar_t *w) { return GetEnvironmentVariableW(name, w, n); }

static char *no_slash(char *s) {
    size_t top = s ? root(s) : 0, n = s ? strlen(s) : 0;
    while (n > top && slash(s[n - 1])) s[--n] = '\0';
    return s;
}

char *ck_full_path(const char *path) {
    wchar_t *w = ck_wide(path);
    char *s = filled(full, w);
    DWORD code = GetLastError();
    free(w);
    if (!s) ck_fail_code(path[0] ? code : ERROR_INVALID_NAME, "Can't work out the path \"%s\"", path);
    return s;
}

char *ck_exe_folder(void) {
    char *s = filled(exe, NULL), *folder = ck_folder(s ? s : "");
    free(s);
    return folder;
}

char *ck_settings_folder(const char *app) {
    char *s = filled(variable, L"APPDATA");
    if (!s) {
        ck_fail_why("APPDATA isn't set", "Can't find the settings folder");
        return NULL;
    }
    char *folder = ck_join(s, app);
    free(s);
    return folder;
}

char *ck_temp_folder(void) {
    char *s = no_slash(filled(temp, NULL));
    return s ? s : ck_strdup(".");
}

/* ---------------------------------------------------------------- folders */

static int64_t ticks(FILETIME t) { return (int64_t)((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime); }

bool ck_list_folder(ck_files *f, const char *folder) {
    f->n = 0;
    ck_arena_reset(&f->text);
    char *all = ck_join(folder[0] ? folder : ".", "*");
    wchar_t *w = ck_wide_path(all);
    free(all);
    WIN32_FIND_DATAW d;
    HANDLE h = FindFirstFileExW(w, FindExInfoBasic, &d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    DWORD code = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    free(w);
    size_t len = strlen(folder);
    const char *between = !len || slash(folder[len - 1]) ? "" : "\\";
    while (!code) {
        const wchar_t *c = d.cFileName;
        if (wcscmp(c, L".") != 0 && wcscmp(c, L"..") != 0) {
            ck_file e = {.size = (int64_t)((uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow),
                         .modified = ticks(d.ftLastWriteTime),
                         .created = ticks(d.ftCreationTime),
                         .is_dir = (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0,
                         .hidden = (d.dwFileAttributes & FILE_ATTRIBUTE_HIDDEN) != 0};
            /* Files kept online (OneDrive) are "reparse points" too, but lead nowhere else. */
            e.is_link = (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(d.dwReserved0);
            char name[MAX_PATH * 3 + 1]; /* a name has at most 255 UTF-16 units, each at most 3 bytes */
            size_t n = (size_t)WideCharToMultiByte(CP_UTF8, 0, c, -1, name, sizeof name, NULL, NULL), gap = strlen(between);
            char *path = ck_arena_alloc(&f->text, len + gap + n); /* n counts the NUL */
            memcpy(path, folder, len);
            memcpy(path + len, between, gap);
            memcpy(path + len + gap, name, n);
            e.path = path;
            e.name = path + len + gap;
            CK_PUSH(f->v, f->n, f->cap, e);
        }
        if (!FindNextFileW(h, &d)) code = GetLastError();
    }
    if (h != INVALID_HANDLE_VALUE) FindClose(h);
    else if (code == ERROR_FILE_NOT_FOUND && ck_is_dir(folder)) code = ERROR_NO_MORE_FILES; /* an empty drive has no "." */
    else if (code == ERROR_PATH_NOT_FOUND && !ck_is_dir(folder)) code = ck_is_file(folder) ? ERROR_DIRECTORY : ERROR_FILE_NOT_FOUND;
    if (code == ERROR_NO_MORE_FILES) return true;
    f->n = 0;
    return ck_fail_code(code, "Can't read the folder %s", folder);
}

void ck_files_free(ck_files *f) {
    free(f->v);
    ck_arena_free(&f->text);
    *f = (ck_files){0};
}

DWORD ck_facts_(const char *path, WIN32_FILE_ATTRIBUTE_DATA *d); /* in base.c */

int64_t ck_file_time(const char *path) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    DWORD code = ck_facts_(path, &d);
    if (!code) return ticks(d.ftLastWriteTime);
    ck_fail_code(code, "Can't read %s", path);
    return -1;
}

bool ck_move(const char *from, const char *to, bool replace) {
    wchar_t *a = ck_wide_path(from), *b = ck_wide_path(to);
    DWORD code = MoveFileExW(a, b, MOVEFILE_COPY_ALLOWED | (replace ? MOVEFILE_REPLACE_EXISTING : 0)) ? 0 : GetLastError();
    free(a);
    free(b);
    return !code || ck_fail_code(code, "Can't move %s to %s", from, to);
}
#else
static char *current_dir(void) {
    for (size_t cap = 512;; cap *= 2) {
        char *buf = ck_alloc(cap);
        if (getcwd(buf, cap)) return buf;
        int err = errno;
        free(buf);
        if (err != ERANGE) return NULL;
    }
}

char *ck_full_path(const char *path) {
    if (!path || !path[0]) {
        ck_fail_code(EINVAL, "Can't work out the path \"%s\"", path ? path : "");
        return NULL;
    }
    char *raw = NULL;
    if (path[0] == '/') {
        raw = ck_strdup(path);
    } else {
        char *cwd = current_dir();
        if (!cwd) {
            ck_fail_code((unsigned long)errno, "Can't work out the path \"%s\"", path);
            return NULL;
        }
        raw = ck_format("%s/%s", cwd, path);
        free(cwd);
    }
    /* Lexical normalization (works even when the target does not exist yet). */
    const char **parts = NULL;
    size_t *lens = NULL, n = 0, cap = 0;
    for (const char *p = raw; *p;) {
        while (slash(*p)) p++;
        const char *start = p;
        while (*p && !slash(*p)) p++;
        size_t len = (size_t)(p - start);
        if (!len || (len == 1 && start[0] == '.')) continue;
        if (len == 2 && start[0] == '.' && start[1] == '.') {
            if (n) n--;
            continue;
        }
        if (n == cap) {
            cap = cap ? cap * 2 : 16;
            parts = ck_realloc(parts, cap * sizeof *parts);
            lens = ck_realloc(lens, cap * sizeof *lens);
        }
        parts[n] = start, lens[n] = len, n++;
    }
    ck_text out = {0};
    if (!n) {
        ck_addc(&out, '/');
    } else {
        for (size_t i = 0; i < n; i++) ck_addc(&out, '/'), ck_addn(&out, parts[i], lens[i]);
    }
    free(parts), free(lens), free(raw);
    return ck_take(&out);
}

char *ck_exe_folder(void) {
    char *exe = NULL;
#ifdef __APPLE__
    uint32_t sz = 0;
    _NSGetExecutablePath(NULL, &sz);
    if (sz) {
        char *buf = ck_alloc(sz + 1);
        if (_NSGetExecutablePath(buf, &sz) == 0) {
            char *real = realpath(buf, NULL);
            exe = real ? ck_strdup(real) : ck_full_path(buf);
            free(real);
        }
        free(buf);
    }
#else
    for (size_t cap = 512;; cap *= 2) {
        char *buf = ck_alloc(cap);
        ssize_t got = readlink("/proc/self/exe", buf, cap - 1);
        if (got < 0) got = readlink("/proc/curproc/file", buf, cap - 1);
        if (got < 0) {
            free(buf);
            break;
        }
        if ((size_t)got < cap - 1) {
            buf[got] = '\0';
            exe = buf;
            break;
        }
        free(buf);
    }
#endif
    char *folder = ck_folder(exe ? exe : "");
    free(exe);
    return folder;
}

char *ck_settings_folder(const char *app) {
#ifdef __APPLE__
    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        ck_fail_why("HOME isn't set", "Can't find the settings folder");
        return NULL;
    }
    char *base = ck_join(home, "Library/Application Support");
    char *folder = ck_join(base, app);
    free(base);
    return folder;
#else
    const char *xdg = getenv("XDG_CONFIG_HOME");
    if (xdg && xdg[0]) return ck_join(xdg, app);
    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        ck_fail_why("HOME isn't set", "Can't find the settings folder");
        return NULL;
    }
    char *base = ck_join(home, ".config");
    char *folder = ck_join(base, app);
    free(base);
    return folder;
#endif
}

char *ck_temp_folder(void) {
    const char *t = getenv("TMPDIR");
    if (!t || !t[0]) t = getenv("TMP");
    if (!t || !t[0]) t = getenv("TEMP");
    if (!t || !t[0]) t = "/tmp";
    char *s = ck_strdup(t);
    size_t n = strlen(s);
    while (n > 1 && slash(s[n - 1])) s[--n] = '\0';
    return s;
}

/* ---------------------------------------------------------------- folders */

static int64_t ts_to_ticks(struct timespec ts) {
    return ((int64_t)ts.tv_sec + 11644473600LL) * 10000000LL + (int64_t)(ts.tv_nsec / 100);
}

static int64_t stat_mtime(const struct stat *st) {
#ifdef __APPLE__
    return ts_to_ticks(st->st_mtimespec);
#else
    return ts_to_ticks(st->st_mtim);
#endif
}

static int64_t stat_ctime(const struct stat *st) {
#ifdef __APPLE__
    return ts_to_ticks(st->st_birthtimespec);
#else
    return ts_to_ticks(st->st_ctim);
#endif
}

bool ck_list_folder(ck_files *f, const char *folder) {
    f->n = 0;
    ck_arena_reset(&f->text);
    const char *open_path = folder[0] ? folder : ".";
    DIR *d = opendir(open_path);
    if (!d) return ck_fail_code((unsigned long)errno, "Can't read the folder %s", folder);
    size_t len = strlen(folder);
    const char *between = !len || slash(folder[len - 1]) ? "" : "/";
    size_t gap = strlen(between);
    int err = 0;
    for (;;) {
        errno = 0;
        struct dirent *ent = readdir(d);
        if (!ent) {
            err = errno;
            break;
        }
        const char *c = ent->d_name;
        if (strcmp(c, ".") == 0 || strcmp(c, "..") == 0) continue;
        size_t n = strlen(c) + 1;
        char *path = ck_arena_alloc(&f->text, len + gap + n);
        memcpy(path, folder, len);
        memcpy(path + len, between, gap);
        memcpy(path + len + gap, c, n);
        struct stat st;
        if (lstat(path, &st) != 0) continue; /* vanished between readdir and lstat */
        bool is_link = S_ISLNK(st.st_mode);
        bool is_dir = S_ISDIR(st.st_mode);
        if (is_link) {
            struct stat target;
            if (stat(path, &target) == 0 && S_ISDIR(target.st_mode)) is_dir = true;
        }
        ck_file e = {
            .name = path + len + gap,
            .path = path,
            .size = is_dir ? 0 : (int64_t)st.st_size,
            .modified = stat_mtime(&st),
            .created = stat_ctime(&st),
            .is_dir = is_dir,
            .is_link = is_link,
            .hidden = c[0] == '.',
        };
        CK_PUSH(f->v, f->n, f->cap, e);
    }
    closedir(d);
    if (!err) return true;
    f->n = 0;
    return ck_fail_code((unsigned long)err, "Can't read the folder %s", folder);
}

void ck_files_free(ck_files *f) {
    free(f->v);
    ck_arena_free(&f->text);
    *f = (ck_files){0};
}

int64_t ck_file_time(const char *path) {
    struct stat st;
    if (stat(path, &st) == 0) return stat_mtime(&st);
    ck_fail_code((unsigned long)errno, "Can't read %s", path);
    return -1;
}

bool ck_move(const char *from, const char *to, bool replace) {
    struct stat st;
    if (lstat(from, &st) != 0) return ck_fail_code((unsigned long)errno, "Can't move %s to %s", from, to);
    if (!replace) {
        struct stat dst;
        if (lstat(to, &dst) == 0) return ck_fail_code(EEXIST, "Can't move %s to %s", from, to);
    }
    if (rename(from, to) == 0) return true;
    int err = errno;
    if (err == EXDEV && !S_ISDIR(st.st_mode)) {
        if (!ck_copy_file(from, to)) return false;
        if (unlink(from) == 0) return true;
        err = errno;
    }
    return ck_fail_code((unsigned long)err, "Can't move %s to %s", from, to);
}
#endif

static bool copy_inside(const char *from, const char *to) {
    ck_files f = {0};
    bool ok = ck_make_dirs(to) && ck_list_folder(&f, from);
    for (size_t i = 0; ok && i < f.n; i++) {
        if (f.v[i].is_link) continue;
        char *there = ck_join(to, f.v[i].name);
        ok = f.v[i].is_dir ? copy_inside(f.v[i].path, there) : ck_copy_file(f.v[i].path, there);
        free(there);
    }
    ck_files_free(&f);
    return ok;
}
bool ck_copy_tree(const char *from, const char *to) {
    char *a = ck_full_path(from), *b = ck_full_path(to);
    bool ok = a && b;
    if (ok) {
#ifdef _WIN32
        char *la = ck_lower(a), *lb = ck_lower(b);
#else
        char *la = ck_strdup(a), *lb = ck_strdup(b);
#endif
        size_t n = strlen(la);
        while (n && slash(la[n - 1])) n--;
        /* it would copy its own copy, and so on */
        if (!strncmp(la, lb, n) && (!lb[n] || slash(lb[n]))) ok = ck_fail("Can't copy %s to %s: that is inside it", from, to);
        free(la), free(lb);
    }
    if (ok) ok = copy_inside(from, to);
    free(a), free(b);
    return ok;
}

/* ---------------------------------------------------------------- deleting */

#ifdef _WIN32
bool ck_remove_folder(const char *path) {
    wchar_t *w = ck_wide_path(path);
    DWORD code = RemoveDirectoryW(w) ? 0 : GetLastError();
    free(w);
    return !code || ck_fail_code(code, "Can't delete the folder %s", path);
}

static bool gone(DWORD code) { return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND; }

typedef struct {
    wchar_t *w; /* where we are: always \\?\ and the full path, so that a folder named ".. " is that and not the one above */
    size_t cap;
    WIN32_FIND_DATAW d;
    DWORD code; /* the first failure, and where */
    char *at;
} doomed;

static void note(doomed *k, DWORD code) {
    if (k->code || !code || gone(code)) return;
    k->code = code;
    bool share = wcsncmp(k->w, L"\\\\?\\UNC\\", 8) == 0;
    char *s = ck_narrow(k->w + (share ? 8 : 4));
    k->at = share ? ck_format("\\\\%s", s) : ck_strdup(s);
    free(s);
}

static void remove_one(doomed *k, DWORD attributes) {
    bool dir = attributes & FILE_ATTRIBUTE_DIRECTORY;
    if (dir ? RemoveDirectoryW(k->w) : DeleteFileW(k->w)) return;
    DWORD code = GetLastError();
    if (code == ERROR_ACCESS_DENIED && (attributes & FILE_ATTRIBUTE_READONLY)) {
        SetFileAttributesW(k->w, attributes & ~(DWORD)FILE_ATTRIBUTE_READONLY);
        if (dir ? RemoveDirectoryW(k->w) : DeleteFileW(k->w)) return;
        code = GetLastError();
        SetFileAttributesW(k->w, attributes);
    }
    if (code != ERROR_DIR_NOT_EMPTY || !k->code) note(k, code);
}

static bool leads_away(const WIN32_FIND_DATAW *d) {
    return (d->dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) && IsReparseTagNameSurrogate(d->dwReserved0);
}

/* Everything in the folder k->w, which is len long. The names are read first: deleting while reading can skip some. */
static void remove_inside(doomed *k, size_t len) {
    struct item { size_t name; DWORD attributes; bool enter; } *v = NULL;
    wchar_t *names = NULL;
    size_t n = 0, cap = 0, used = 0, room = 0;
    if (len + 260 > k->cap) k->w = ck_realloc(k->w, (k->cap = len * 2 + 260) * sizeof *k->w);
    wcscpy(k->w + len, L"\\*");
    HANDLE h = FindFirstFileExW(k->w, FindExInfoBasic, &k->d, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
    DWORD code = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    k->w[len] = 0;
    while (!code) {
        const wchar_t *c = k->d.cFileName;
        if (wcscmp(c, L".") != 0 && wcscmp(c, L"..") != 0) {
            size_t z = wcslen(c) + 1;
            if (used + z > room) names = ck_realloc(names, (room = room * 2 + z + 1000) * sizeof *names);
            memcpy(names + used, c, z * sizeof *c);
            DWORD a = k->d.dwFileAttributes;
            struct item e = {used, a, (a & FILE_ATTRIBUTE_DIRECTORY) && !leads_away(&k->d)};
            CK_PUSH(v, n, cap, e);
            used += z;
        }
        if (!FindNextFileW(h, &k->d)) code = GetLastError();
    }
    if (h != INVALID_HANDLE_VALUE) FindClose(h);
    if (code != ERROR_NO_MORE_FILES) note(k, code);
    for (size_t i = 0; i < n; i++) {
        size_t z = wcslen(names + v[i].name);
        k->w[len] = L'\\';
        wcscpy(k->w + len + 1, names + v[i].name); /* a name is at most 255, and there was room for 258 */
        if (v[i].enter) remove_inside(k, len + 1 + z);
        remove_one(k, v[i].attributes);
        k->w[len] = 0;
    }
    free(v);
    free(names);
}

bool ck_remove_tree(const char *path) {
    char *all = path[0] && path[root(path)] ? ck_full_path(path) : NULL;
    if (!all || !all[root(all)]) {
        free(all);
        return ck_fail_why("that is not a folder of its own", "Won't delete everything in \"%s\"", path);
    }
    size_t n = strlen(all);
    while (slash(all[n - 1])) all[--n] = 0; /* "link\" would be what the link leads to */
    bool raw = strncmp(all, "\\\\?\\", 4) == 0, share = !raw && slash(all[0]);
    char *whole = ck_format("%s%s", raw ? "" : share ? "\\\\?\\UNC\\" : "\\\\?\\", all + (share ? 2 : 0));
    doomed k = {.w = ck_wide(whole)};
    free(whole);
    free(all);
    size_t len = wcslen(k.w);
    k.cap = len + 1;
    DWORD a = GetFileAttributesW(k.w), code = a == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
    if (!code && !(a & FILE_ATTRIBUTE_DIRECTORY)) code = ERROR_DIRECTORY;
    if (!code) {
        bool link = false;
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
            HANDLE h = FindFirstFileW(k.w, &k.d);
            if (h == INVALID_HANDLE_VALUE) code = GetLastError();
            else link = leads_away(&k.d), FindClose(h);
        }
        if (!code && !link) remove_inside(&k, len);
        if (!code) remove_one(&k, a);
    }
    if (code && !gone(code)) ck_fail_code(code, "Can't delete the folder %s", path);
    else if (k.code) ck_fail_code(code = k.code, "Can't delete %s", k.at);
    else code = 0;
    free(k.w);
    free(k.at);
    return !code;
}

/* ---------------------------------------------------------------- Explorer */

/* What to start, or NULL. Explorer takes its arguments apart in its own way: only \\, and quotes around the path alone. */
char *ck_show_line_(const char *path);
char *ck_show_line_(const char *path) {
    char *all = ck_full_path(path);
    if (!all) return NULL;
    wchar_t *w = ck_wide_path(all);
    DWORD code = GetFileAttributesW(w) == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
    free(w);
    char *line = code ? NULL : ck_format("explorer.exe /select,\"%s\"", all);
    if (code) ck_fail_code(code, "Can't show %s", path);
    free(all);
    return line;
}

bool ck_show_file(const char *path) {
    char *line = ck_show_line_(path);
    if (!line) return false;
    wchar_t exe[MAX_PATH + 16], *w = ck_wide(line);
    free(line);
    UINT n = GetWindowsDirectoryW(exe, MAX_PATH);
    wcscpy(exe + (n < MAX_PATH ? n : 0), L"\\explorer.exe"); /* never one that happens to be in our own folder */
    STARTUPINFOW si = {.cb = sizeof si};
    PROCESS_INFORMATION pi;
    DWORD code = CreateProcessW(exe, w, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi) ? 0 : GetLastError();
    free(w);
    if (code) return ck_fail_code(code, "Can't show %s", path);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}
#else
bool ck_remove_folder(const char *path) {
    return rmdir(path) == 0 || ck_fail_code((unsigned long)errno, "Can't delete the folder %s", path);
}

typedef struct {
    int code;
    char *at;
} doomed;

static void note(doomed *k, int code, const char *path) {
    if (k->code || !code || code == ENOENT) return;
    k->code = code;
    k->at = ck_strdup(path);
}

static void remove_inside(doomed *k, const char *dir) {
    DIR *d = opendir(dir);
    if (!d && (errno == EACCES || errno == EPERM)) {
        chmod(dir, 0700);
        d = opendir(dir);
    }
    if (!d) {
        note(k, errno, dir);
        return;
    }
    ck_list names = {0};
    int err = 0;
    for (;;) {
        errno = 0;
        struct dirent *ent = readdir(d);
        if (!ent) {
            err = errno;
            break;
        }
        if (strcmp(ent->d_name, ".") != 0 && strcmp(ent->d_name, "..") != 0) ck_list_add(&names, ent->d_name);
    }
    closedir(d);
    if (err) note(k, err, dir);
    for (size_t i = 0; i < names.n; i++) {
        char *child = ck_format("%s/%s", dir, names.v[i]);
        struct stat st;
        if (lstat(child, &st) == 0) {
            if (S_ISDIR(st.st_mode)) {
                remove_inside(k, child);
                if (rmdir(child) != 0) {
                    int e = errno;
                    if ((e == EACCES || e == EPERM) && chmod(dir, 0700) == 0 && rmdir(child) == 0) e = 0;
                    if (e && (e != ENOTEMPTY || !k->code)) note(k, e, child);
                }
            } else if (unlink(child) != 0) {
                int e = errno;
                if ((e == EACCES || e == EPERM) && chmod(dir, 0700) == 0 && unlink(child) == 0) e = 0;
                if (e) note(k, e, child);
            }
        }
        free(child);
    }
    ck_list_free(&names);
}

bool ck_remove_tree(const char *path) {
    char *all = path[0] && path[root(path)] ? ck_full_path(path) : NULL;
    if (!all || !all[root(all)]) {
        free(all);
        return ck_fail_why("that is not a folder of its own", "Won't delete everything in \"%s\"", path);
    }
    size_t n = strlen(all);
    while (n > 1 && slash(all[n - 1])) all[--n] = '\0';
    struct stat st;
    int code = lstat(all, &st) == 0 ? 0 : errno;
    doomed k = {0};
    if (!code) {
        if (S_ISLNK(st.st_mode)) {
            if (unlink(all) != 0) code = errno;
        } else if (!S_ISDIR(st.st_mode)) {
            code = ENOTDIR;
        } else {
            remove_inside(&k, all);
            if (rmdir(all) != 0) {
                int e = errno;
                if (e != ENOENT && (e != ENOTEMPTY || !k.code)) note(&k, e, all);
            }
        }
    }
    if (code && code != ENOENT) ck_fail_code((unsigned long)code, "Can't delete the folder %s", path);
    else if (k.code) ck_fail_code((unsigned long)(code = k.code), "Can't delete %s", k.at);
    else code = 0;
    free(all);
    free(k.at);
    return !code;
}

bool ck_recycle(const char *path) {
    struct stat st;
    if (lstat(path, &st) != 0) return ck_fail_code((unsigned long)errno, "Can't put %s in the Recycle Bin", path);
    return ck_fail_why("not supported on this platform", "Can't put %s in the Recycle Bin", path);
}

bool ck_show_file(const char *path) {
    char *all = ck_full_path(path);
    if (!all) return false;
    struct stat st;
    if (lstat(all, &st) != 0) {
        int err = errno;
        free(all);
        return ck_fail_code((unsigned long)err, "Can't show %s", path);
    }
    pid_t pid = fork();
    if (pid == 0) {
#ifdef __APPLE__
        execlp("open", "open", "-R", all, (char *)NULL);
#else
        char *dir = S_ISDIR(st.st_mode) ? all : ck_folder(all);
        execlp("xdg-open", "xdg-open", dir[0] ? dir : ".", (char *)NULL);
#endif
        _exit(127);
    }
    int err = pid < 0 ? errno : 0;
    free(all);
    return !err || ck_fail_code((unsigned long)err, "Can't show %s", path);
}
#endif
