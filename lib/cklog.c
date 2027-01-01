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
#include "cklog.h"

#include <stdarg.h>
#include <stdlib.h>

#ifdef _WIN32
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
#else
#include "ckthread.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define FULL ((int64_t)2 << 20)
#define KEEP 3

static ck_lock lock;
static int file_fd = -1;
static char *name;
static int64_t size, limit;
static ck_level least = CK_INFO;
static bool copy = true;

static int open_it(const char *path, bool trunc) {
    int fd = open(path, O_WRONLY | O_CREAT | (trunc ? O_TRUNC : O_APPEND) | O_CLOEXEC, 0666);
    int code = fd < 0 ? errno : 0;
    file_fd = code ? -1 : fd;
    struct stat st;
    size = file_fd >= 0 && fstat(file_fd, &st) == 0 ? (int64_t)st.st_size : 0;
    return code;
}

static void close_it(void) {
    if (file_fd >= 0) close(file_fd);
    file_fd = -1;
}

static bool move(const char *from, const char *to) {
    if (rename(from, to) == 0) return true;
    if (from == name) {
        int in = open(from, O_RDONLY);
        if (in >= 0) {
            int out = open(to, O_WRONLY | O_CREAT | O_TRUNC, 0666);
            if (out >= 0) {
                char buf[32768];
                for (ssize_t r; (r = read(in, buf, sizeof buf)) > 0;)
                    for (ssize_t off = 0, w; off < r && (w = write(out, buf + off, (size_t)(r - off))) > 0; off += w) {}
                close(out);
            }
            close(in);
        }
    }
    return false;
}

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
    if (!moved && open_it(name, true) == 0) close_it();
    open_it(name, false);
    limit = size + FULL;
}

bool ck_log_open(const char *path) {
    ck_lock_take(&lock);
    close_it();
    free(name);
    name = ck_strdup(path);
    int code = open_it(path, false);
    limit = FULL;
    ck_lock_give(&lock);
    return !code || ck_fail_code((unsigned long)code, "Can't write the log %s", path);
}

void ck_log_close(void) {
    ck_lock_take(&lock);
    close_it();
    free(name);
    name = NULL;
    ck_lock_give(&lock);
}

void ck_log_level(ck_level l) {
    ck_lock_take(&lock);
    least = l;
    ck_lock_give(&lock);
}

void ck_log_stderr(bool on) {
    ck_lock_take(&lock);
    copy = on;
    ck_lock_give(&lock);
}

void ck_log(ck_level level, const char *fmt, ...) {
    static const char *const names[] = {"DEBUG", "INFO ", "WARNING", "ERROR"};
    int saved_errno = errno;
    ck_lock_take(&lock);
    bool wanted = level >= least && (file_fd >= 0 || copy);
    ck_lock_give(&lock);
    if (wanted) {
        va_list ap, again;
        va_start(ap, fmt);
        va_copy(again, ap);
        int n = vsnprintf(NULL, 0, fmt, again);
        va_end(again);
        ck_text t = {0};
        ck_reserve(&t, (size_t)(n > 0 ? n : 0) + 64);
        ck_lock_take(&lock); /* the time is read inside, so the lines are in order */
        struct timespec ts = {0};
        clock_gettime(CLOCK_REALTIME, &ts);
        struct tm tm = {0};
        localtime_r(&ts.tv_sec, &tm);
        ck_addf(&t, "%04d-%02d-%02d %02d:%02d:%02d,%03d ", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min, tm.tm_sec, (int)(ts.tv_nsec / 1000000));
        size_t words = t.len;
        ck_addf(&t, "%s ", names[level]);
        ck_reserve(&t, (size_t)(n > 0 ? n : 0) + 1);
        if (n > 0) t.len += (size_t)vsnprintf(t.p + t.len, (size_t)n + 1, fmt, ap);
        ck_addc(&t, '\n');
        if (file_fd >= 0) {
            size_t put = 0;
            while (put < t.len) {
                ssize_t w = write(file_fd, t.p + put, t.len - put);
                if (w < 0) {
                    if (errno == EINTR) continue;
                    break;
                }
                if (w == 0) break;
                put += (size_t)w;
            }
            size += (int64_t)put;
            if (size >= limit) start_over();
        }
        if (copy) fputs(t.p + words, stderr);
        ck_lock_give(&lock);
        if (copy) fflush(stderr);
        ck_text_free(&t);
        va_end(ap);
    }
    errno = saved_errno;
}
#endif
