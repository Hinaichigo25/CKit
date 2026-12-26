#include "ckpath.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ---------------------------------------------------------------- pieces */

static bool slash(char c) { return c == '\\' || c == '/'; }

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
    if (!n || drive(name) || (slash(name[0]) && slash(name[1]))) return ck_strdup(name);
    while (slash(*name)) name++;
    return ck_format("%s%s%s", folder, slash(folder[n - 1]) || !*name ? "" : "\\", name);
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
        if (len == n && _strnicmp(exts, ext, n) == 0) return true;
        exts += len;
    }
    return false;
}

/* ---------------------------------------------------------------- comparing */

static unsigned upper(unsigned char c) { return c >= 'a' && c <= 'z' ? c - 32u : c; }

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

/* Windows' table turns no other letter into a plain one, so plain text is found byte by byte. */
static bool plain(const char *s) {
    while (*s && !(*s & 0x80)) s++;
    return !*s;
}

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

char *ck_lower(const char *s) { return recased(s, false); }
char *ck_upper(const char *s) { return recased(s, true); }

/* ---------------------------------------------------------------- places */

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
        char *la = ck_lower(a), *lb = ck_lower(b);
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
