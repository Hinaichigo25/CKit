/* ckcache.c - see ckcache.h.

   An entry is one file and nothing else, so that ck_cache_path can hand it out as it is: folder\ab\abcdef..., named by
   the SHA-256 of its key. What has to be known about it sits in the file's three times:
       written   when it was put
       accessed  when it was last used (set by us; Windows itself keeps this time only loosely)
       created   until when it is good; 1980 stands for "by max_age" and 2100 for "never", two dates that
                 every kind of disk can keep (a USB stick's FAT knows no others, and keeps "written" only to 2 s)
   Nothing is kept in memory but the totals, so several programs can share a folder. */
#define __USE_MINGW_ANSI_STDIO 1
#include "ckcache.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "ckhash.h"
#include "ckpath.h"
#include "cksort.h"
#include "ckthread.h"

#define SECOND 10000000LL
#define NEVER INT64_MAX
#define BY_AGE_MARK 119600928000000000LL /* 1980-01-02 */
#define NEVER_MARK 157470048000000000LL  /* 2100-01-02 */
#define DAY (86400 * SECOND)
#define USED_EVERY (60 * SECOND)   /* the time of last use is written at most this often: getting stays a read */
#define TMP_TOO_OLD (3600 * SECOND) /* a half-written file this old belongs to a program that is gone */

struct ck_cache {
    char *folder;
    int64_t max_bytes, max_age, ahead; /* ages in 100 ns, as Windows counts */
    ck_lock lock;                      /* for the totals */
    int64_t bytes;
    size_t count;
    bool counted;
    LONG serial; /* for names of files being written */
};

static int64_t ticks(FILETIME t) { return (int64_t)((uint64_t)t.dwHighDateTime << 32 | t.dwLowDateTime); }
static FILETIME filetime(int64_t t) { return (FILETIME){(DWORD)t, (DWORD)((uint64_t)t >> 32)}; }
static int64_t now(const ck_cache *c) {
    FILETIME t;
    GetSystemTimeAsFileTime(&t);
    return ticks(t) + c->ahead;
}
static int64_t span(double seconds) { return seconds >= 9e11 ? NEVER : (int64_t)(seconds * (double)SECOND); }

/* folder\ab\abcdef... for a key. */
static char *entry_path(const ck_cache *c, const char *key) {
    uint8_t sum[CK_SHA256];
    char name[2 * CK_SHA256 + 1];
    ck_sha256(key, strlen(key), sum);
    ck_hex(sum, 20, name); /* 160 bits are plenty, and keep paths short */
    return ck_format("%s\\%.2s\\%s", c->folder, name, name);
}
typedef struct {
    int64_t size, written, used, until;
} facts;
static bool look(const wchar_t *wpath, facts *f) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(wpath, GetFileExInfoStandard, &d) || (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) return false;
    f->size = (int64_t)((uint64_t)d.nFileSizeHigh << 32 | d.nFileSizeLow);
    f->written = ticks(d.ftLastWriteTime), f->used = ticks(d.ftLastAccessTime), f->until = ticks(d.ftCreationTime);
    return true;
}
static int64_t good_until(const ck_cache *c, const facts *f) {
    if (f->until >= NEVER_MARK - DAY) return NEVER;
    if (f->until > BY_AGE_MARK + DAY) return f->until; /* a lifetime of its own */
    return c->max_age ? f->written + c->max_age : NEVER;
}
static bool good(const ck_cache *c, const facts *f) {
    int64_t until = good_until(c, f);
    return until == NEVER || now(c) < until;
}
static void counts(ck_cache *c, int64_t bytes, int n) {
    ck_lock_take(&c->lock);
    c->bytes += bytes, c->count = (size_t)((int64_t)c->count + n);
    if (c->bytes < 0) c->bytes = 0;
    ck_lock_give(&c->lock);
}
/* Removes an entry's file and takes it off the totals. A file that is open elsewhere goes when it is closed. */
static bool remove_file(ck_cache *c, const wchar_t *wpath, int64_t size) {
    if (!DeleteFileW(wpath)) return GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND;
    counts(c, -size, -1);
    return true;
}
static HANDLE open_entry(const wchar_t *wpath, DWORD access) {
    return CreateFileW(wpath, access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
}
/* Sets the times of an entry; 0 leaves one as it is. */
static bool stamp(const wchar_t *wpath, int64_t written, int64_t used, int64_t until) {
    HANDLE h = open_entry(wpath, FILE_WRITE_ATTRIBUTES);
    if (h == INVALID_HANDLE_VALUE) return false;
    FILETIME w = filetime(written), a = filetime(used), u = filetime(until);
    bool ok = SetFileTime(h, until ? &u : NULL, used ? &a : NULL, written ? &w : NULL) != 0;
    CloseHandle(h);
    return ok;
}
static void used_now(ck_cache *c, const wchar_t *wpath, const facts *f) {
    int64_t t = now(c);
    if (t - f->used > USED_EVERY || t < f->used) stamp(wpath, 0, t, 0);
}

ck_cache *ck_cache_open(const char *folder, const ck_cache_how *how) {
    char *full = ck_full_path(folder);
    if (!full || !ck_make_dirs(full)) return free(full), NULL;
    ck_cache *c = ck_calloc(1, sizeof *c);
    c->folder = full;
    if (how) c->max_bytes = how->max_bytes, c->max_age = how->max_age > 0 ? span(how->max_age) : 0;
    return c;
}
void ck_cache_close(ck_cache *c) {
    if (!c) return;
    free(c->folder), free(c);
}
void ck_cache_pretend(ck_cache *c, double seconds_later) { c->ahead = (int64_t)(seconds_later * (double)SECOND); }

/* ---- going through the folder ---- */
typedef struct {
    wchar_t *wpath;
    int64_t size, used;
} kept;
typedef struct {
    kept *v;
    size_t n, cap;
} kept_list;
CK_SORT_FN(sort_oldest_first, kept, a->used < b->used)

/* Every file in the cache. With list: those that stay are noted there. With all: everything is removed. Otherwise
   what is out of date goes, and half-written files nobody will finish. False if something could not be removed. */
static bool sweep(ck_cache *c, kept_list *list, bool all) {
    bool ok = true;
    int64_t bytes = 0, t = now(c);
    size_t count = 0;
    for (int d = 0; d < 256; d++) {
        wchar_t pattern[MAX_PATH * 2];
        wchar_t *wfolder = ck_wide_path(c->folder);
        size_t flen = wcslen(wfolder);
        if (flen > MAX_PATH) {
            free(wfolder);
            return ck_fail("The cache folder's path is too long: %s", c->folder);
        }
        swprintf(pattern, MAX_PATH * 2, L"%ls\\%02x\\*", wfolder, d);
        free(wfolder);
        WIN32_FIND_DATAW f;
        HANDLE find = FindFirstFileExW(pattern, FindExInfoBasic, &f, FindExSearchNameMatch, NULL, FIND_FIRST_EX_LARGE_FETCH);
        if (find == INVALID_HANDLE_VALUE) continue;
        size_t dir_len = wcslen(pattern) - 1;
        do {
            if (f.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            wchar_t wpath[MAX_PATH * 2 + 300];
            memcpy(wpath, pattern, dir_len * sizeof *wpath);
            wcscpy(wpath + dir_len, f.cFileName);
            facts e = {(int64_t)((uint64_t)f.nFileSizeHigh << 32 | f.nFileSizeLow), ticks(f.ftLastWriteTime), ticks(f.ftLastAccessTime), ticks(f.ftCreationTime)};
            bool half = wcsstr(f.cFileName, L".new") != NULL;
            if (all || (half ? t - e.written > TMP_TOO_OLD : !good(c, &e))) {
                if (!DeleteFileW(wpath) && GetLastError() != ERROR_FILE_NOT_FOUND) ok = false;
                continue;
            }
            if (half) continue;
            bytes += e.size, count++;
            if (list) {
                kept k = {_wcsdup(wpath), e.size, e.used};
                CK_PUSH(list->v, list->n, list->cap, k);
            }
        } while (FindNextFileW(find, &f));
        FindClose(find);
        if (all) pattern[dir_len - 1] = 0, RemoveDirectoryW(pattern);
    }
    ck_lock_take(&c->lock);
    c->bytes = bytes, c->count = count, c->counted = true;
    ck_lock_give(&c->lock);
    return ok;
}
void ck_cache_tidy(ck_cache *c) {
    kept_list list = {0};
    sweep(c, c->max_bytes ? &list : NULL, false);
    if (c->max_bytes && c->bytes > c->max_bytes) {
        sort_oldest_first(list.v, list.n);
        int64_t aim = c->max_bytes - c->max_bytes / 10;
        for (size_t i = 0; i < list.n && c->bytes > aim; i++) remove_file(c, list.v[i].wpath, list.v[i].size);
    }
    for (size_t i = 0; i < list.n; i++) free(list.v[i].wpath);
    free(list.v);
}
static void need_counts(ck_cache *c) {
    if (!c->counted) sweep(c, NULL, false);
}
int64_t ck_cache_bytes(ck_cache *c) {
    need_counts(c);
    return c->bytes;
}
size_t ck_cache_count(ck_cache *c) {
    need_counts(c);
    return c->count;
}
bool ck_cache_clear(ck_cache *c) {
    if (sweep(c, NULL, true)) return true;
    sweep(c, NULL, false); /* count what stayed */
    return ck_fail("Not everything in %s could be removed: some of it is in use", c->folder);
}

/* ---- one entry ---- */
/* The entry's file if it is there and good. What is out of date is removed on the way. */
static wchar_t *find_good(ck_cache *c, const char *key, facts *f, char **path_out) {
    char *path = entry_path(c, key);
    wchar_t *wpath = ck_wide_path(path);
    bool found = look(wpath, f);
    if (found && !good(c, f)) need_counts(c), remove_file(c, wpath, f->size), found = false;
    if (found && path_out) *path_out = path;
    else free(path);
    if (found) return wpath;
    free(wpath);
    return NULL;
}
void *ck_cache_get(ck_cache *c, const char *key, size_t *len) {
    if (len) *len = 0;
    facts f;
    wchar_t *wpath = find_good(c, key, &f, NULL);
    if (!wpath) return NULL;
    char *data = NULL;
    HANDLE h = open_entry(wpath, GENERIC_READ);
    LARGE_INTEGER size;
    if (h != INVALID_HANDLE_VALUE && GetFileSizeEx(h, &size) && (uint64_t)size.QuadPart < SIZE_MAX - 1) {
        size_t n = (size_t)size.QuadPart, got = 0;
        data = malloc(n + 1);
        while (data && got < n) {
            DWORD part = 0;
            if (!ReadFile(h, data + got, (DWORD)(n - got > (1u << 30) ? (1u << 30) : n - got), &part, NULL) || !part) break;
            got += part;
        }
        if (data && got == n) {
            data[n] = 0;
            if (len) *len = n;
        } else free(data), data = NULL;
    }
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (data) used_now(c, wpath, &f);
    free(wpath);
    return data;
}
char *ck_cache_path(ck_cache *c, const char *key) {
    facts f;
    char *path = NULL;
    wchar_t *wpath = find_good(c, key, &f, &path);
    if (!wpath) return NULL;
    used_now(c, wpath, &f);
    free(wpath);
    return path;
}
bool ck_cache_has(ck_cache *c, const char *key) {
    facts f;
    wchar_t *wpath = find_good(c, key, &f, NULL);
    free(wpath);
    return wpath != NULL;
}
double ck_cache_age(ck_cache *c, const char *key) {
    char *path = entry_path(c, key);
    wchar_t *wpath = ck_wide_path(path);
    facts f;
    double age = look(wpath, &f) ? (double)(now(c) - f.written) / (double)SECOND : -1;
    free(path), free(wpath);
    return age < 0 && age != -1 ? 0 : age;
}
void ck_cache_remove(ck_cache *c, const char *key) {
    char *path = entry_path(c, key);
    wchar_t *wpath = ck_wide_path(path);
    facts f;
    if (look(wpath, &f)) need_counts(c), remove_file(c, wpath, f.size);
    free(path), free(wpath);
}
/* The times of an entry put now with that lifetime: -1 for the cache's own, 0 for never. */
static void times_for(const ck_cache *c, double seconds, int64_t *written, int64_t *until) {
    *written = now(c);
    *until = seconds < 0 ? BY_AGE_MARK : seconds == 0 || span(seconds) >= NEVER_MARK - DAY - *written ? NEVER_MARK : *written + span(seconds);
}
bool ck_cache_renew(ck_cache *c, const char *key) {
    char *path = entry_path(c, key);
    wchar_t *wpath = ck_wide_path(path);
    facts f;
    bool ok = look(wpath, &f);
    if (ok) {
        bool own = f.until > BY_AGE_MARK + DAY && f.until < NEVER_MARK - DAY; /* its own lifetime starts again */
        int64_t t = now(c), until = own && f.until > f.written ? t + (f.until - f.written) : own ? t : f.until;
        ok = stamp(wpath, t, t, until);
    }
    free(path), free(wpath);
    return ok;
}
char *ck_cache_new_path(ck_cache *c, const char *key) {
    char *path = entry_path(c, key), *folder = ck_folder(path);
    char *fresh = ck_make_dirs(folder) ? ck_format("%s.%lu-%ld.new", path, (unsigned long)GetCurrentProcessId(), (long)InterlockedIncrement(&c->serial)) : NULL;
    free(path), free(folder);
    return fresh;
}
void ck_cache_drop(const char *new_path) {
    wchar_t *w = new_path ? ck_wide_path(new_path) : NULL;
    if (w) DeleteFileW(w);
    free(w);
}
bool ck_cache_keep(ck_cache *c, const char *key, const char *new_path, double seconds) {
    char *path = entry_path(c, key);
    wchar_t *wpath = ck_wide_path(path), *wnew = ck_wide_path(new_path);
    facts old, fresh;
    need_counts(c);
    bool was = look(wpath, &old), ok = look(wnew, &fresh);
    if (!ok) ck_fail("There is no file %s to keep in the cache", new_path);
    else {
        int64_t written, until;
        times_for(c, seconds, &written, &until);
        stamp(wnew, written, written, until);
        /* someone reading the old entry right now can hold the name for a moment */
        for (int tries = 0; !(ok = MoveFileExW(wnew, wpath, MOVEFILE_REPLACE_EXISTING) != 0) && tries < 50 && GetLastError() == ERROR_ACCESS_DENIED; tries++) Sleep(2);
        if (!ok) ck_fail_code(GetLastError(), "Can't keep %s in the cache", new_path), DeleteFileW(wnew);
    }
    if (ok) counts(c, fresh.size - (was ? old.size : 0), was ? 0 : 1);
    free(path), free(wpath), free(wnew);
    if (ok && c->max_bytes && c->bytes > c->max_bytes) ck_cache_tidy(c);
    return ok;
}
bool ck_cache_put_for(ck_cache *c, const char *key, const void *data, size_t len, double seconds) {
    char *fresh = ck_cache_new_path(c, key);
    if (!fresh) return false;
    bool ok = ck_write_file(fresh, data, len) && ck_cache_keep(c, key, fresh, seconds);
    if (!ok) {
        char *why = ck_strdup(ck_error()); /* cleaning up must not replace the reason */
        ck_cache_drop(fresh);
        ck_fail("%s", why);
        free(why);
    }
    free(fresh);
    return ok;
}
bool ck_cache_put(ck_cache *c, const char *key, const void *data, size_t len) { return ck_cache_put_for(c, key, data, len, -1); }
