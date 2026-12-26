/* ckwatch.c - see ckwatch.h. */
#include "ckwatch.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "ckpath.h"
#include "cktime.h"

typedef struct {
    ck_change_kind kind;
    char *path, *from; /* below the folder; from is NULL unless it moved */
    double ready;      /* when it may be told */
} pending;
struct ck_watch {
    HANDLE dir, event;
    OVERLAPPED ov;
    bool reading, deep, dead, lost; /* reading: Windows has the buffer. lost: CK_WATCH_LOST is owed */
    double settle;
    char *folder;
    char *moved_from; /* a rename comes as two notes: this is the first, waiting for the second */
    pending *v;
    size_t n, cap;
    char *path, *from; /* what the last ck_watch_next gave out */
    DWORD buf[16384];  /* 64 KB, the most a network drive takes; DWORDs so that it is aligned as Windows wants */
};

static bool begin_read(ck_watch *w) {
    DWORD what = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_SIZE;
    ResetEvent(w->event);
    w->reading = ReadDirectoryChangesW(w->dir, w->buf, sizeof w->buf, w->deep, what, NULL, &w->ov, NULL) != 0;
    if (!w->reading) w->dead = w->lost = true; /* the folder is gone, or the drive */
    return w->reading;
}
ck_watch *ck_watch_open(const char *folder, const ck_watch_how *how) {
    static const ck_watch_how plain;
    if (!how) how = &plain;
    wchar_t *wide = ck_wide_path(folder);
    HANDLE dir = CreateFileW(wide, FILE_LIST_DIRECTORY, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING,
                             FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, NULL);
    DWORD code = GetLastError();
    free(wide);
    if (dir == INVALID_HANDLE_VALUE) return ck_fail_code(code, "Can't watch %s", folder), NULL;
    ck_watch *w = ck_calloc(1, sizeof *w);
    w->dir = dir, w->deep = how->deep, w->settle = how->settle == 0 ? 0.25 : how->settle < 0 ? 0 : how->settle;
    w->folder = ck_strdup(folder);
    for (size_t n = strlen(w->folder); n > 1 && (w->folder[n - 1] == '\\' || w->folder[n - 1] == '/') && w->folder[n - 2] != ':'; n--) w->folder[n - 1] = 0;
    w->event = CreateEventW(NULL, TRUE, FALSE, NULL);
    w->ov.hEvent = w->event;
    if (!begin_read(w)) {
        code = GetLastError();
        ck_watch_close(w);
        return ck_fail_code(code, "Can't watch %s", folder), NULL; /* a file, not a folder, or a drive that can't tell */
    }
    w->dead = w->lost = false;
    return w;
}
static void drop(ck_watch *w, size_t i) {
    free(w->v[i].path), free(w->v[i].from);
    memmove(w->v + i, w->v + i + 1, (--w->n - i) * sizeof *w->v);
}
void ck_watch_close(ck_watch *w) {
    if (!w) return;
    if (w->reading) { /* Windows still writes into the buffer: take it back first */
        DWORD bytes;
        CancelIoEx(w->dir, &w->ov);
        GetOverlappedResult(w->dir, &w->ov, &bytes, TRUE);
    }
    CloseHandle(w->dir);
    if (w->event) CloseHandle(w->event);
    while (w->n) drop(w, w->n - 1);
    free(w->v), free(w->folder), free(w->moved_from), free(w->path), free(w->from), free(w);
}
bool ck_watch_ok(const ck_watch *w) { return !w->dead; }

/* The newest change that is waiting for this path, or w->n. */
static size_t waiting(ck_watch *w, const char *path) {
    for (size_t i = w->n; i-- > 0;)
        if (!ck_compare_nocase(w->v[i].path, path)) return i;
    return w->n;
}
/* Takes a change in: on its own, or worked into one that is waiting for the same file. */
static void note(ck_watch *w, ck_change_kind kind, const char *path, const char *from, double now) {
    size_t i = waiting(w, path);
    if (i < w->n) {
        pending *p = &w->v[i];
        ck_change_kind was = p->kind;
        p->ready = now + w->settle;
        if (kind == CK_CHANGED && was != CK_REMOVED) return;                     /* written again: still new, changed, or moved */
        if (kind == CK_REMOVED && was == CK_ADDED) { drop(w, i); return; }       /* it came and went: nothing to tell */
        if (kind == CK_REMOVED && was == CK_CHANGED) { p->kind = CK_REMOVED; return; }
        if (kind == CK_ADDED && was == CK_REMOVED) { p->kind = CK_CHANGED; return; } /* another in its place */
    }
    pending p = {kind, ck_strdup(path), from ? ck_strdup(from) : NULL, now + w->settle};
    CK_PUSH(w->v, w->n, w->cap, p);
}
static void renamed(ck_watch *w, const char *from, const char *to, double now) {
    size_t i = waiting(w, from);
    if (i < w->n && w->v[i].kind == CK_ADDED) { /* written under another name first, as programs do to save safely */
        drop(w, i);
        note(w, CK_ADDED, to, NULL, now);
        return;
    }
    if (i < w->n && w->v[i].kind == CK_CHANGED) drop(w, i), note(w, CK_MOVED, to, from, now), note(w, CK_CHANGED, to, NULL, now);
    else note(w, CK_MOVED, to, from, now);
}
/* Takes in what Windows has written into the buffer, if it has, and asks for more. */
static void pump(ck_watch *w) {
    DWORD bytes = 0;
    while (w->reading && GetOverlappedResult(w->dir, &w->ov, &bytes, FALSE)) {
        w->reading = false;
        double now = ck_seconds();
        if (!bytes) w->lost = true; /* more than the buffer holds: Windows threw it all away */
        for (const FILE_NOTIFY_INFORMATION *f = (const void *)w->buf; bytes; f = (const void *)((const char *)f + f->NextEntryOffset)) {
            size_t chars = f->FileNameLength / sizeof(wchar_t);
            wchar_t *wide = ck_alloc((chars + 1) * sizeof *wide);
            memcpy(wide, f->FileName, chars * sizeof *wide), wide[chars] = 0;
            char *name = ck_narrow(wide);
            free(wide);
            switch (f->Action) {
            case FILE_ACTION_ADDED: note(w, CK_ADDED, name, NULL, now); break;
            case FILE_ACTION_REMOVED: note(w, CK_REMOVED, name, NULL, now); break;
            case FILE_ACTION_MODIFIED: note(w, CK_CHANGED, name, NULL, now); break;
            case FILE_ACTION_RENAMED_OLD_NAME:
                free(w->moved_from), w->moved_from = name, name = NULL;
                break;
            case FILE_ACTION_RENAMED_NEW_NAME:
                if (w->moved_from) renamed(w, w->moved_from, name, now);
                else note(w, CK_ADDED, name, NULL, now);
                free(w->moved_from), w->moved_from = NULL;
                break;
            }
            free(name);
            if (!f->NextEntryOffset) break;
        }
        begin_read(w);
    }
    if (w->reading && GetLastError() != ERROR_IO_INCOMPLETE) w->reading = false, w->dead = w->lost = true; /* the folder was removed */
}
static bool give(ck_watch *w, ck_change *c, ck_change_kind kind, const char *path, const char *from) {
    free(w->path), free(w->from);
    w->path = *path ? ck_join(w->folder, path) : ck_strdup(""), w->from = from ? ck_join(w->folder, from) : ck_strdup("");
    *c = (ck_change){kind, w->path, w->from, kind != CK_REMOVED && kind != CK_WATCH_LOST && ck_is_dir(w->path)};
    return true;
}
bool ck_watch_next(ck_watch *w, ck_change *c, double seconds) {
    double until = ck_seconds() + (seconds > 0 ? seconds : 0);
    for (;;) {
        pump(w);
        double now = ck_seconds(), soonest = -1;
        if (w->lost) { /* what was waiting is part of what the app now looks at afresh */
            w->lost = false;
            while (w->n) drop(w, w->n - 1);
            return give(w, c, CK_WATCH_LOST, "", NULL);
        }
        for (size_t i = 0; i < w->n; i++) { /* the oldest that has been left alone long enough */
            pending *p = &w->v[i];
            if (p->ready > now) {
                if (soonest < 0 || p->ready < soonest) soonest = p->ready;
                continue;
            }
            give(w, c, p->kind, p->path, p->from);
            drop(w, i);
            return true;
        }
        if (w->dead && !w->n) return false;
        double wait = seconds < 0 ? (soonest < 0 ? 3600 : soonest - now) : (soonest >= 0 && soonest < until ? soonest : until) - now;
        if (seconds >= 0 && now >= until) return false;
        if (wait < 0) wait = 0;
        if (w->reading) WaitForSingleObject(w->event, (DWORD)(wait * 1000) + 1);
        else Sleep((DWORD)(wait * 1000) + 1);
    }
}
