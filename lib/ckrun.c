#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include "ckrun.h"

#include <process.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#include <shellapi.h>

#include "ckpath.h"

/* ---------------------------------------------------------------- finding it */

static char *full_if_file(char *path) {
    char *full = ck_is_file(path) ? ck_full_path(path) : NULL;
    free(path);
    return full;
}

char *ck_find_program(const char *name) {
    char *file = ck_has_ext(name, ".exe .com .bat .cmd") ? ck_strdup(name) : ck_format("%s.exe", name);
    char *found = NULL;
    if (strpbrk(name, "\\/:")) {
        found = full_if_file(ck_strdup(file));
    } else if (name[0]) {
        char *here = ck_exe_folder();
        found = full_if_file(ck_join(here, file));
        free(here);
        const wchar_t *w = found ? NULL : _wgetenv(L"PATH");
        char *path = w ? ck_narrow(w) : ck_strdup("");
        for (char *p = path, *next; !found && p; p = next) {
            next = strchr(p, ';');
            if (next) *next++ = '\0';
            size_t n = strlen(p);
            if (n > 1 && p[0] == '"' && p[n - 1] == '"') p[n - 1] = '\0', p++;
            bool absolute = (p[0] && p[1] == ':' && (p[2] == '\\' || p[2] == '/')) || (p[0] == '\\' && p[1] == '\\');
            if (absolute) found = full_if_file(ck_join(p, file)); /* "." there would mean the current folder */
        }
        free(path);
    }
    free(file);
    if (!found) ck_fail_code(ERROR_FILE_NOT_FOUND, "Can't find the program %s", name);
    return found;
}

char **ck_args(int *count) {
    int n = 0;
    wchar_t **w = CommandLineToArgvW(GetCommandLineW(), &n);
    if (!w) n = 0;
    ck_text t = {0};
    for (int i = 0; i < n; i++) {
        char *s = ck_narrow(w[i]);
        ck_addn(&t, s, strlen(s) + 1);
        free(s);
    }
    LocalFree(w);
    char **args = ck_alloc(((size_t)n + 1) * sizeof *args + t.len), *p = (char *)(args + n + 1);
    if (t.len) memcpy(p, t.p, t.len);
    for (int i = 0; i < n; i++, p += strlen(p) + 1) args[i] = p;
    args[n] = NULL;
    ck_text_free(&t);
    if (count) *count = n;
    return args;
}

/* ---------------------------------------------------------------- starting it */

/* The way CommandLineToArgvW and C's own startup take apart again. */
static void add_quoted(ck_text *t, const char *arg) {
    if (*arg && !strpbrk(arg, " \t\n\v\"")) {
        ck_add(t, arg);
        return;
    }
    ck_addc(t, '"');
    for (const char *p = arg;; p++) {
        size_t slashes = strspn(p, "\\");
        p += slashes;
        if (!*p || *p == '"') slashes = slashes * 2 + (*p == '"'); /* before a quote they count double */
        while (slashes--) ck_addc(t, '\\');
        if (!*p) break;
        ck_addc(t, *p);
    }
    ck_addc(t, '"');
}

static void close_it(HANDLE *h) {
    if (*h) CloseHandle(*h);
    *h = NULL;
}

typedef struct {
    HANDLE process, job;
    HANDLE in, out, err; /* our ends of its pipes */
} child;

static DWORD start(child *c, const wchar_t *exe, wchar_t *line, const wchar_t *folder, bool together) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE in = NULL, out = NULL, err = NULL; /* its ends */
    LPPROC_THREAD_ATTRIBUTE_LIST list = NULL;
    bool listed = false;
    DWORD code = 0;
    PROCESS_INFORMATION pi = {0};
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit = {.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE};
    SIZE_T size = 0;

    bool ok = CreatePipe(&in, &c->in, &sa, 0) && CreatePipe(&c->out, &out, &sa, 0) && (together || CreatePipe(&c->err, &err, &sa, 0));
    ok = ok && (c->job = CreateJobObjectW(NULL, NULL)) != NULL &&
         SetInformationJobObject(c->job, JobObjectExtendedLimitInformation, &limit, sizeof limit);
    HANDLE ours[3] = {c->in, c->out, c->err};
    for (int i = 0; i < 3; i++)
        if (ours[i]) SetHandleInformation(ours[i], HANDLE_FLAG_INHERIT, 0);
    if (ok) {
        /* Only these reach it: not what another thread has open, nor our ends, which would keep the pipes from ending. */
        HANDLE give[3] = {in, out, err};
        InitializeProcThreadAttributeList(NULL, 1, 0, &size);
        list = ck_alloc(size);
        ok = listed = InitializeProcThreadAttributeList(list, 1, 0, &size) != 0;
        ok = ok && UpdateProcThreadAttribute(list, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, give, (together ? 2 : 3) * sizeof *give, NULL, NULL);
        STARTUPINFOEXW si = {.StartupInfo = {.cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES, .hStdInput = in, .hStdOutput = out, .hStdError = together ? out : err},
                             .lpAttributeList = list};
        /* It inherits this. Without it a missing DLL or a crash can open a box that nobody sees, and it waits for an answer. */
        static SRWLOCK lock = SRWLOCK_INIT;
        AcquireSRWLockExclusive(&lock);
        UINT mode = GetErrorMode();
        SetErrorMode(mode | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
        ok = ok && CreateProcessW(exe, line, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | EXTENDED_STARTUPINFO_PRESENT, NULL, folder,
                                  &si.StartupInfo, &pi);
        if (!ok) code = GetLastError();
        SetErrorMode(mode);
        ReleaseSRWLockExclusive(&lock);
    }
    if (ok && !AssignProcessToJobObject(c->job, pi.hProcess)) { /* suspended until here, so it can't start anything outside */
        code = GetLastError();
        TerminateProcess(pi.hProcess, 1);
        ok = false;
    }
    if (!ok && !code) code = GetLastError();
    if (ok) ResumeThread(pi.hThread);
    if (listed) DeleteProcThreadAttributeList(list);
    free(list);
    close_it(&pi.hThread);
    if (ok) c->process = pi.hProcess;
    else close_it(&pi.hProcess);
    close_it(&in), close_it(&out), close_it(&err);
    return code;
}

/* ---------------------------------------------------------------- talking to it */

static unsigned __stdcall read_out(void *arg) {
    void **a = arg;
    ck_text *t = a[1];
    char b[16384];
    for (DWORD n; ReadFile(a[0], b, sizeof b, &n, NULL); ) ck_addn(t, b, n);
    return 0;
}

typedef struct {
    HANDLE *to;
    const char *p;
    size_t n;
} letter;

static unsigned __stdcall write_in(void *arg) {
    letter *l = arg;
    while (l->n) {
        DWORD n = 0;
        if (!WriteFile(*l->to, l->p, l->n < 65536 ? (DWORD)l->n : 65536, &n, NULL)) break; /* it doesn't want the rest */
        l->p += n;
        l->n -= n;
    }
    close_it(l->to); /* the end of its input */
    return 0;
}

/* The last line that says something, for the reason. */
static void last_line(const ck_text *t, const char **s, int *n) {
    size_t to = t->len;
    while (to && (unsigned char)t->p[to - 1] <= ' ') to--;
    size_t from = to;
    while (from && t->p[from - 1] != '\n' && t->p[from - 1] != '\r') from--;
    *s = t->p ? t->p + from : "";
    *n = (int)(to - from < 400 ? to - from : 400);
}

bool ck_run(ck_ran *r, const char *const *args, const ck_run_how *how) {
    static const ck_run_how plain = {0};
    if (!how) how = &plain;
    ck_text_clear(&r->out);
    ck_text_clear(&r->err);
    r->code = -1;
    r->started = r->timed_out = false;

    char *exe = ck_find_program(args[0]);
    if (!exe) return false;
    if (ck_has_ext(exe, ".bat .cmd")) { /* cmd.exe would read the arguments its own way, and could run parts of them */
        free(exe);
        return ck_fail_why("it is a batch file; run the program it starts instead", "Can't run %s", args[0]);
    }
    ck_text t = {0};
    for (size_t i = 0; args[i]; i++) {
        if (i) ck_addc(&t, ' ');
        add_quoted(&t, i ? args[i] : exe);
    }
    wchar_t *line = ck_wide(t.p), *wexe = ck_wide(exe), *folder = how->folder ? ck_wide(how->folder) : NULL;
    ck_text_free(&t);
    free(exe);

    child c = {0};
    bool too_long = wcslen(line) > 32766;
    DWORD code = too_long ? 1 : start(&c, wexe, line, folder, how->errors_in_out);
    free(line), free(wexe), free(folder);
    if (code) {
        close_it(&c.in), close_it(&c.out), close_it(&c.err), close_it(&c.job);
        if (too_long) return ck_fail_why("its arguments are too long; use a file or its input", "Can't run %s", args[0]);
        if (how->folder && !ck_is_dir(how->folder)) return ck_fail("Can't run %s: the folder %s isn't there", args[0], how->folder);
        return ck_fail_code(code, "Can't run %s", args[0]);
    }

    r->started = true;

    /* Three pipes at once: whichever we didn't look after would fill up and stop it. */
    letter l = {&c.in, how->input, how->input ? how->input_len : 0};
    void *out[2] = {c.out, &r->out}, *err[2] = {c.err, &r->err};
    HANDLE t_in = NULL, t_out = NULL, t_err = NULL;
    if (l.n) t_in = (HANDLE)_beginthreadex(NULL, 0, write_in, &l, 0, NULL);
    else close_it(&c.in);
    t_out = (HANDLE)_beginthreadex(NULL, 0, read_out, out, 0, NULL);
    if (c.err) t_err = (HANDLE)_beginthreadex(NULL, 0, read_out, err, 0, NULL);
    bool able = t_out && (t_in || !l.n) && (t_err || !c.err);

    if (able) r->timed_out = WaitForSingleObject(c.process, how->timeout_ms ? how->timeout_ms : INFINITE) == WAIT_TIMEOUT;
    DWORD ended = 0;
    if (able && !r->timed_out && GetExitCodeProcess(c.process, &ended)) r->code = (int)ended;
    TerminateJobObject(c.job, 1); /* also what it left behind, which would hold the pipes open */
    HANDLE *threads[] = {&t_in, &t_out, &t_err};
    for (int i = 0; i < 3; i++) {
        if (!*threads[i]) continue;
        WaitForSingleObject(*threads[i], INFINITE);
        close_it(threads[i]);
    }
    close_it(&c.in), close_it(&c.out), close_it(&c.err), close_it(&c.process), close_it(&c.job);

    if (r->code == 0) return true;
    if (!able) return ck_fail_why("Windows gave no thread for it", "Can't run %s", args[0]);
    const char *s;
    int n;
    last_line(r->err.len ? &r->err : &r->out, &s, &n);
    const char *colon = n ? ": " : "";
    if (r->timed_out) return ck_fail("%s was stopped after %g seconds%s%.*s", args[0], how->timeout_ms / 1000.0, colon, n, s);
    if (r->code < -255 || r->code > 0xFFFFFF) return ck_fail("%s crashed (0x%08X)%s%.*s", args[0], (unsigned)r->code, colon, n, s);
    return ck_fail("%s failed with code %d%s%.*s", args[0], r->code, colon, n, s);
}

/* ---- between programs ---- */

static HANDLE named(const char *name, const char *kind, bool *there) { /* Windows' name for ours: no \ in it, and for this user's session */
    ck_text t = {0};
    ck_addf(&t, "Local\\CKit %s %s", kind, name);
    for (char *p = t.p + 6; *p; p++)
        if (*p == '\\') *p = '/';
    wchar_t *w = ck_wide(t.p);
    HANDLE h = CreateMutexW(NULL, FALSE, w);
    *there = h && GetLastError() == ERROR_ALREADY_EXISTS;
    if (!h) ck_fail_code(GetLastError(), "Can't share \"%s\" with other programs", name);
    free(w), ck_text_free(&t);
    return h;
}
bool ck_first_copy(const char *name) {
    static SRWLOCK lock = SRWLOCK_INIT;
    static struct asked { /* no memory of its own: it would count as never freed */
        char name[120];
        bool first;
    } v[32];
    static size_t n;
    AcquireSRWLockExclusive(&lock);
    size_t i = 0;
    while (i < n && strcmp(v[i].name, name)) i++;
    bool first = i < n && v[i].first;
    if (i == n) { /* the handle stays open until this program ends: that is what keeps the name ours */
        bool there;
        HANDLE h = named(name, "first", &there);
        first = h && !there;
        if (n < 32 && ck_copy(v[n].name, sizeof v[n].name, name)) v[n++].first = first;
        else if (h && there) CloseHandle(h); /* not remembered: at least never claim the name by asking again */
    }
    ReleaseSRWLockExclusive(&lock);
    return first;
}
ck_program_lock *ck_program_lock_take(const char *name, double seconds) {
    bool there;
    HANDLE h = named(name, "lock", &there);
    if (!h) return NULL;
    DWORD r = WaitForSingleObject(h, seconds < 0 ? INFINITE : (DWORD)(seconds * 1000 + 0.5));
    if (r == WAIT_OBJECT_0 || r == WAIT_ABANDONED) return (ck_program_lock *)h; /* abandoned: the one that had it ended without giving it back */
    CloseHandle(h);
    ck_fail("Another program is using \"%s\" and did not finish in %g seconds", name, seconds);
    return NULL;
}
void ck_program_lock_give(ck_program_lock *l) {
    if (!l) return;
    ReleaseMutex((HANDLE)l), CloseHandle((HANDLE)l);
}

void ck_ran_free(ck_ran *r) {
    ck_text_free(&r->out);
    ck_text_free(&r->err);
    *r = (ck_ran){0};
}
