/* cksettings.c - see cksettings.h. */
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
#include "cksettings.h"

#include "ckhash.h"
#include "ckjson.h"
#include "ckpath.h"

#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include "ckthread.h"
#include "cktime.h"

#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

typedef struct {
    char *name, *text;
    bool add, nocase;
} list_edit;

struct ck_settings {
    char *path;
    pyj_val *now;    /* an object: the file, with what was changed here */
    ck_list changed; /* the names set or removed here since the last save */
    list_edit *edits; /* texts put into or taken out of lists since then, in order; never of a name in `changed` */
    size_t n_edits, cap_edits;
    bool ok, garbled; /* garbled: the file was read, and is not settings */
};

/* The file as an object of ours. *ok: false if it is there and can't be read (a folder, no permission) or, with
   *garbled, is not settings. */
static pyj_val *read_file(const char *path, bool *ok, bool *garbled) {
    size_t len;
    char *text = ck_read_file(path, &len);
    *ok = text || ck_missing(), *garbled = false;
    pyj_val *all = NULL;
    if (text) {
        ck_json d = {0};
        const pyj_val *v = ck_json_read(&d, text, len);
        if (v && v->kind == PYJ_OBJECT) all = ck_json_copy(v);
        else *garbled = true, *ok = ck_fail_why(v ? "it is not a list of names and values" : d.error, "Can't read the settings in %s", path);
        ck_json_free(&d);
        free(text);
    }
    return all ? all : pyj_object();
}
static pyj_val *find(const pyj_val *obj, const char *name) { return (pyj_val *)ck_json_get(obj, name); }
/* Forgets the edits of one name, or of all (NULL). True if there were any. */
static bool forget_edits(ck_settings *s, const char *name) {
    size_t kept = 0, before = s->n_edits;
    for (size_t i = 0; i < before; i++) {
        list_edit e = s->edits[i];
        if (name && strcmp(e.name, name)) s->edits[kept++] = e;
        else free(e.name), free(e.text);
    }
    s->n_edits = kept;
    return kept < before;
}
/* Does it to obj's list. False: nothing to do. */
static bool apply(pyj_val *obj, const list_edit *e) {
    const pyj_val *old = find(obj, e->name);
    if (old && old->kind != PYJ_ARRAY) old = NULL; /* as for reading: something of another kind is no list */
    pyj_val *now = pyj_array();
    bool found = false;
    for (size_t i = 0; old && i < ck_json_len(old); i++) {
        const pyj_val *v = ck_json_at(old, i);
        const char *t = ck_json_str(v);
        bool same = t && !(e->nocase ? ck_compare_nocase(t, e->text) : strcmp(t, e->text));
        found |= same;
        if (!same || e->add) pyj_array_push(now, ck_json_copy(v));
    }
    if (found == e->add) return pyj_free(now), false;
    if (e->add) pyj_array_push(now, pyj_str(e->text));
    pyj_object_set(obj, e->name, now);
    return true;
}
static bool same(const pyj_val *a, const pyj_val *b) {
    if (!a || !b) return a == b;
    char *x = pyj_dumps(a, -1), *y = pyj_dumps(b, -1);
    bool eq = x && y && !strcmp(x, y);
    free(x), free(y);
    return eq;
}
static void touched(ck_settings *s, const char *name) {
    forget_edits(s, name);
    if (!ck_list_has(&s->changed, name)) ck_list_add(&s->changed, name);
}
static void set(ck_settings *s, const char *name, pyj_val *v) { /* takes v over */
    if (same(find(s->now, name), v) && !forget_edits(s, name)) pyj_free(v);
    else pyj_object_set(s->now, name, v), touched(s, name);
}

ck_settings *ck_settings_open(const char *path) {
    ck_settings *s = ck_calloc(1, sizeof *s);
    s->path = ck_strdup(path);
    s->now = read_file(path, &s->ok, &s->garbled);
    return s;
}
void ck_settings_close(ck_settings *s) {
    if (!s) return;
    forget_edits(s, NULL);
    pyj_free(s->now), ck_list_free(&s->changed), free(s->edits);
    free(s->path), free(s);
}
bool ck_settings_ok(const ck_settings *s) { return s->ok; }

bool ck_settings_bool(const ck_settings *s, const char *name, bool otherwise) {
    const pyj_val *v = find(s->now, name);
    return v && v->kind == PYJ_BOOL ? v->u.bval : otherwise;
}
int64_t ck_settings_int(const ck_settings *s, const char *name, int64_t otherwise) {
    const pyj_val *v = find(s->now, name);
    return v && (v->kind == PYJ_INT || v->kind == PYJ_FLOAT) ? ck_json_int(v, otherwise) : otherwise;
}
double ck_settings_num(const ck_settings *s, const char *name, double otherwise) {
    const pyj_val *v = find(s->now, name);
    return v && (v->kind == PYJ_INT || v->kind == PYJ_FLOAT) ? ck_json_num(v, otherwise) : otherwise;
}
const char *ck_settings_text(const ck_settings *s, const char *name, const char *otherwise) {
    const char *t = ck_json_str(find(s->now, name));
    return t ? t : otherwise;
}
bool ck_settings_list(const ck_settings *s, const char *name, ck_list *out) {
    const pyj_val *v = find(s->now, name);
    if (!v || v->kind != PYJ_ARRAY) return false;
    for (size_t i = 0; i < ck_json_len(v); i++) {
        const char *t = ck_json_str(ck_json_at(v, i));
        if (t) ck_list_add(out, t);
    }
    return true;
}
bool ck_settings_has(const ck_settings *s, const char *name) { return find(s->now, name) != NULL; }

void ck_settings_set_bool(ck_settings *s, const char *name, bool v) { set(s, name, pyj_bool(v)); }
void ck_settings_set_int(ck_settings *s, const char *name, int64_t v) { set(s, name, pyj_int(v)); }
void ck_settings_set_num(ck_settings *s, const char *name, double v) { set(s, name, pyj_float(v)); }
void ck_settings_set_text(ck_settings *s, const char *name, const char *v) { set(s, name, pyj_str(v)); }
void ck_settings_set_list(ck_settings *s, const char *name, const ck_list *v) {
    pyj_val *a = pyj_array();
    for (size_t i = 0; i < v->n; i++) pyj_array_push(a, pyj_str(v->v[i]));
    set(s, name, a);
}
static void edit(ck_settings *s, const char *name, const char *text, bool add, bool nocase) {
    list_edit e = {(char *)name, (char *)text, add, nocase};
    if (!apply(s->now, &e) || ck_list_has(&s->changed, name)) return; /* a list that is saved whole takes it along */
    e.name = ck_strdup(name), e.text = ck_strdup(text);
    CK_PUSH(s->edits, s->n_edits, s->cap_edits, e);
}
void ck_settings_list_add(ck_settings *s, const char *name, const char *text, bool nocase) { edit(s, name, text, true, nocase); }
void ck_settings_list_remove(ck_settings *s, const char *name, const char *text, bool nocase) { edit(s, name, text, false, nocase); }
void ck_settings_remove(ck_settings *s, const char *name) {
    if (pyj_object_del(s->now, name)) touched(s, name);
}
bool ck_settings_changed(const ck_settings *s) { return s->changed.n || s->n_edits; }

/* The file as it is now, with what was changed here on top. A file that can't be read changes nothing here. */
static void merge(ck_settings *s) {
    pyj_val *file = read_file(s->path, &s->ok, &s->garbled);
    if (!s->ok) {
        pyj_free(file);
        return;
    }
    for (size_t i = 0; i < s->changed.n; i++) {
        const char *name = s->changed.v[i];
        const pyj_val *mine = find(s->now, name);
        if (mine) pyj_object_set(file, name, ck_json_copy(mine));
        else pyj_object_del(file, name);
    }
    for (size_t i = 0; i < s->n_edits; i++) apply(file, &s->edits[i]);
    pyj_free(s->now);
    s->now = file;
}
bool ck_settings_reload(ck_settings *s) {
    merge(s);
    return s->ok;
}
static bool save(ck_settings *s);
#ifdef _WIN32
/* Between reading the file and replacing it no other window may do the same, or its change would be lost. NULL if Windows
   gives no such lock, or another program sits on it: then it is saved all the same. */
static HANDLE take_turn(const char *path) {
    char *full = ck_full_path(path), *low = ck_lower(full ? full : path);
    uint8_t sum[CK_SHA1];
    char hex[2 * CK_SHA1 + 1];
    ck_sha1(low, strlen(low), sum), ck_hex(sum, sizeof sum, hex);
    char *name = ck_format("Local\\ckit-settings-%s", hex);
    wchar_t *w = ck_wide(name);
    HANDLE h = CreateMutexW(NULL, FALSE, w);
    free(full), free(low), free(name), free(w);
    DWORD r = h ? WaitForSingleObject(h, 3000) : WAIT_FAILED;
    if (h && r != WAIT_OBJECT_0 && r != WAIT_ABANDONED) CloseHandle(h), h = NULL;
    return h;
}
bool ck_settings_save(ck_settings *s) {
    if (!ck_settings_changed(s)) return true;
    HANDLE turn = take_turn(s->path);
    bool ok = save(s);
    if (turn) ReleaseMutex(turn), CloseHandle(turn);
    return ok;
}
#else
static ck_lock save_lock;

static int take_turn(const char *path) {
    char *full = ck_full_path(path);
    const char *key = full ? full : path;
    uint8_t sum[CK_SHA1];
    char hex[2 * CK_SHA1 + 1];
    ck_sha1(key, strlen(key), sum), ck_hex(sum, sizeof sum, hex);
    char *tmp = ck_temp_folder(), *lpath = ck_format("%s/ckit-settings-%s.lock", tmp, hex);
    free(full), free(tmp);
    int fd = open(lpath, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    free(lpath);
    if (fd < 0) return -1;
    double deadline = ck_seconds() + 3.0;
    for (;;) {
        if (flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
        if (errno != EWOULDBLOCK && errno != EINTR) break;
        if (ck_seconds() >= deadline) break;
        ck_sleep(0.002);
    }
    close(fd);
    return -1;
}
bool ck_settings_save(ck_settings *s) {
    if (!ck_settings_changed(s)) return true;
    ck_lock_take(&save_lock);
    int fd = take_turn(s->path);
    bool ok = save(s);
    if (fd >= 0) flock(fd, LOCK_UN), close(fd);
    ck_lock_give(&save_lock);
    return ok;
}
#endif
static bool save(ck_settings *s) {
    merge(s);
    if (!s->ok && !s->garbled) return false; /* the reason is the one reading left */
    if (!s->ok) {                            /* keep it, in case a person wants it back */
        char *bad = ck_format("%s.bad", s->path);
        bool moved = ck_move(s->path, bad, true);
        free(bad);
        if (!moved) return false;
    }
    char *folder = ck_folder(s->path), *text = pyj_dumps(s->now, 2);
    size_t len = strlen(text);
    text[len] = '\n'; /* in place of the NUL */
    bool ok = (!folder[0] || ck_make_dirs(folder)) && ck_replace_file(s->path, text, len + 1);
    free(folder), free(text);
    if (ok) ck_list_free(&s->changed), forget_edits(s, NULL), s->ok = true;
    return ok;
}
