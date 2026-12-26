#define __USE_MINGW_ANSI_STDIO 1
#include "cklog.h"

#include <stdarg.h>
#include <stdlib.h>
#include <windows.h>

#define FULL ((int64_t)2 << 20)
#define KEEP 3

static SRWLOCK lock = SRWLOCK_INIT;
static HANDLE file; /* NULL while closed */
static char *name;
static int64_t size, limit;
static ck_level least = CK_INFO;
static bool copy = true;

/* Every write goes to the end, whoever else writes. Others may read, rename and delete it meanwhile. */
static DWORD open_it(const char *path, DWORD how) {
    wchar_t *w = ck_wide_path(path);
    HANDLE h = CreateFileW(w, how == TRUNCATE_EXISTING ? GENERIC_WRITE : FILE_APPEND_DATA | SYNCHRONIZE,
                           FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, how, FILE_ATTRIBUTE_NORMAL, NULL);
    DWORD code = h == INVALID_HANDLE_VALUE ? GetLastError() : 0;
    free(w);
    file = code ? NULL : h;
    LARGE_INTEGER n;
    size = file && GetFileSizeEx(file, &n) ? n.QuadPart : 0;
    return code;
}

static void close_it(void) {
    if (file) CloseHandle(file);
    file = NULL;
}

static bool move(const char *from, const char *to) {
    wchar_t *a = ck_wide_path(from), *b = ck_wide_path(to);
    bool ok = MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
    if (!ok && from == name) CopyFileW(a, b, FALSE); /* a viewer that forbids renaming: start_over empties it */
    free(a);
    free(b);
    return ok;
}

/* app.log.2 becomes .3, .1 becomes .2, app.log becomes .1 */
static void start_over(void) {
    close_it();
    char *to = ck_format("%s.%d", name, KEEP);
    bool moved = false;
    for (int i = KEEP - 1; i >= 0; i--) {
        char *from = i ? ck_format("%s.%d", name, i) : name;
        moved = move(from, to);
        free(to);
        to = from;
    }
    if (!moved && open_it(name, TRUNCATE_EXISTING) == 0) close_it();
    open_it(name, OPEN_ALWAYS);
    limit = size + FULL; /* counted from here, so if even that failed it isn't tried again for every line */
}

bool ck_log_open(const char *path) {
    AcquireSRWLockExclusive(&lock);
    close_it();
    free(name);
    name = ck_strdup(path);
    DWORD code = open_it(path, OPEN_ALWAYS);
    limit = FULL;
    ReleaseSRWLockExclusive(&lock);
    return !code || ck_fail_code(code, "Can't write the log %s", path);
}

void ck_log_close(void) {
    AcquireSRWLockExclusive(&lock);
    close_it();
    free(name);
    name = NULL;
    ReleaseSRWLockExclusive(&lock);
}

void ck_log_level(ck_level l) {
    AcquireSRWLockExclusive(&lock);
    least = l;
    ReleaseSRWLockExclusive(&lock);
}

void ck_log_stderr(bool on) {
    AcquireSRWLockExclusive(&lock);
    copy = on;
    ReleaseSRWLockExclusive(&lock);
}

void ck_log(ck_level level, const char *fmt, ...) {
    static const char *const names[] = {"DEBUG", "INFO ", "WARNING", "ERROR"};
    DWORD last = GetLastError();
    AcquireSRWLockShared(&lock);
    bool wanted = level >= least && (file || copy);
    ReleaseSRWLockShared(&lock);
    if (wanted) {
        va_list ap, again;
        va_start(ap, fmt);
        va_copy(again, ap);
        int n = vsnprintf(NULL, 0, fmt, again);
        va_end(again);
        ck_text t = {0};
        ck_reserve(&t, (size_t)(n > 0 ? n : 0) + 64);
        AcquireSRWLockExclusive(&lock); /* the time is read inside, so the lines are in order */
        SYSTEMTIME s;
        GetLocalTime(&s);
        ck_addf(&t, "%04d-%02d-%02d %02d:%02d:%02d,%03d ", s.wYear, s.wMonth, s.wDay, s.wHour, s.wMinute, s.wSecond, s.wMilliseconds);
        size_t words = t.len;
        ck_addf(&t, "%s ", names[level]);
        ck_reserve(&t, (size_t)(n > 0 ? n : 0) + 1);
        if (n > 0) t.len += (size_t)vsnprintf(t.p + t.len, (size_t)n + 1, fmt, ap);
        ck_addc(&t, '\n');
        if (file) {
            DWORD put = 0;
            WriteFile(file, t.p, (DWORD)t.len, &put, NULL);
            size += put;
            if (size >= limit) start_over();
        }
        if (copy) fputs(t.p + words, stderr);
        ReleaseSRWLockExclusive(&lock);
        if (copy) fflush(stderr);
        ck_text_free(&t);
        va_end(ap);
    }
    SetLastError(last);
}
