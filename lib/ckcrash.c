/* ckcrash.c - see ckcrash.h.

   Inside a crash nothing can be trusted: the heap may be broken, a lock may be held by the thread that died, the stack
   may be full. So everything the report needs is made ready when watching begins, the report is written by a thread of
   its own that has waited for this since the start, and that thread uses only memory that is already there and plain
   Windows calls: no malloc, no printf, nothing of CKit's that could want a lock. */
#define __USE_MINGW_ANSI_STDIO 1
#include "ckcrash.h"

#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <dbghelp.h>

#include "ckpath.h"
#include "cksort.h"

enum { NOTE = 512, TEXT = 48 << 10, PATHS = 1024, FRAMES = 48, LOG_TAIL = 6000 };

static struct {
    volatile LONG on;         /* watching */
    wchar_t folder[PATHS];    /* where reports go, ending in \ */
    wchar_t log[PATHS];       /* the log file, or "" */
    char about[256];
    HMODULE exe;              /* the program itself, */
    DWORD64 exe_base;         /* and where its file asks to be loaded: addr2line counts from there. 0 if unknown */
    bool quiet, no_dump;
    HANDLE wake, done, thread;
    LPTOP_LEVEL_EXCEPTION_FILTER before; /* whoever watched before us */
    volatile LONG busy;       /* a report is being written: a second crash, on another thread, waits its turn and gets none */
    /* what the crashed thread hands over */
    EXCEPTION_POINTERS *e;
    DWORD thread_id;
    const char *gave_up;      /* not a crash but the program ending itself: why */
    /* the note, guarded by a lock that is only ever held for a copy */
    volatile LONG note_lock;
    char note[NOTE];
    char text[TEXT];          /* the report is put together here */
    size_t len;
    char tail[LOG_TAIL + 1];
} g;

/* ---- putting text together without the C library ---- */
static void put(const char *s) {
    while (*s && g.len + 1 < TEXT) g.text[g.len++] = *s++;
}
static void put_num(unsigned long long v, int base, int least) {
    char d[24];
    int n = 0;
    do d[n++] = "0123456789ABCDEF"[v % (unsigned)base], v /= (unsigned)base;
    while (v);
    while (n < least) d[n++] = '0';
    while (n && g.len + 1 < TEXT) g.text[g.len++] = d[--n];
}
static void put_wide(const wchar_t *w) {
    char s[PATHS * 3];
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, s, sizeof s, NULL, NULL);
    put(n > 0 ? s : "?");
}
/* "App.exe+0x1A2B3  (addr2line: 0x14001A2B3)" for a place in the program's code; without the second part for a place in
   another file, such as one of Windows' own. */
static void put_place(DWORD64 at) {
    HMODULE m = NULL;
    wchar_t path[PATHS];
    if (!at) { put("nowhere (0)"); return; }
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)(uintptr_t)at, &m) || !m
        || !GetModuleFileNameW(m, path, PATHS)) {
        put("0x"), put_num(at, 16, 1), put("  (in no file: code made at run time, or a wild jump)");
        return;
    }
    const wchar_t *name = path;
    for (const wchar_t *p = path; *p; p++)
        if (*p == L'\\') name = p + 1;
    put_wide(name), put("+0x"), put_num(at - (DWORD64)(uintptr_t)m, 16, 1);
    if (m == g.exe && g.exe_base) put("  (addr2line: 0x"), put_num(g.exe_base + (at - (DWORD64)(uintptr_t)m), 16, 1), put(")");
}
static const char *in_words(DWORD code) {
    switch (code) {
    case EXCEPTION_ACCESS_VIOLATION: return "used memory that is not there";
    case EXCEPTION_STACK_OVERFLOW: return "the stack ran out: a function calls itself without end, or a local array is too large";
    case EXCEPTION_INT_DIVIDE_BY_ZERO: return "divided a whole number by zero";
    case EXCEPTION_ILLEGAL_INSTRUCTION: return "ran something that is no instruction: this processor may lack what the program was built for";
    case EXCEPTION_IN_PAGE_ERROR: return "a file or drive the memory came from could not be read";
    case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "went past the end of an array";
    case EXCEPTION_PRIV_INSTRUCTION: return "ran an instruction programs may not use";
    case EXCEPTION_DATATYPE_MISALIGNMENT: return "read a number from a place it can't be read from";
    case 0xC0000374: return "the heap is damaged: memory was written past its end, or freed twice";
    case 0xC0000409: return "the program stopped itself after finding its own memory damaged";
    default: return "an error Windows names only by number";
    }
}
#if defined(__x86_64__) || defined(_M_X64)
/* The functions that were running, innermost first, found the way Windows itself unwinds. */
static void put_stack(const CONTEXT *from) {
    CONTEXT c = *from;
    for (int i = 0; i < FRAMES && c.Rip; i++) {
        put("  "), put_place(c.Rip), put("\r\n");
        DWORD64 base = 0;
        PRUNTIME_FUNCTION f = RtlLookupFunctionEntry(c.Rip, &base, NULL);
        if (f) {
            PVOID handler_data;
            DWORD64 frame;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, c.Rip, f, &c, &handler_data, &frame, NULL);
        } else { /* a function that set up nothing: where it returns to is on top of the stack, if the stack can be read */
            DWORD64 back = 0;
            SIZE_T got = 0;
            if (!ReadProcessMemory(GetCurrentProcess(), (LPCVOID)(uintptr_t)c.Rsp, &back, sizeof back, &got) || got != sizeof back) break;
            c.Rip = back, c.Rsp += 8;
        }
    }
}
#else
static void put_stack(const CONTEXT *from) { (void)from, put("  (not worked out on this kind of processor)\r\n"); }
#endif

static void write_report(void) {
    SYSTEMTIME t;
    GetLocalTime(&t);
    /* "crash 2026-12-23 14-05-13": the same name for both files */
    wchar_t path[PATHS + 64];
    size_t n = 0;
    while (g.folder[n]) path[n] = g.folder[n], n++;
    const wchar_t *lead = L"crash ";
    while (*lead) path[n++] = *lead++;
    const WORD parts[6] = {t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond};
    for (int i = 0; i < 6; i++) {
        if (i) path[n++] = i == 3 ? L' ' : L'-';
        if (i == 0) path[n++] = (wchar_t)(L'0' + parts[0] / 1000 % 10), path[n++] = (wchar_t)(L'0' + parts[0] / 100 % 10);
        path[n++] = (wchar_t)(L'0' + parts[i] / 10 % 10), path[n++] = (wchar_t)(L'0' + parts[i] % 10);
    }
    size_t ext = n;
    const EXCEPTION_RECORD *r = g.e ? g.e->ExceptionRecord : NULL;

    g.len = 0;
    put(g.about), put("\r\nCrashed on ");
    put_num(t.wYear, 10, 4), put("-"), put_num(t.wMonth, 10, 2), put("-"), put_num(t.wDay, 10, 2), put(" at ");
    put_num(t.wHour, 10, 2), put(":"), put_num(t.wMinute, 10, 2), put(":"), put_num(t.wSecond, 10, 2), put(" (this PC's clock)\r\n\r\nWhat: ");
    if (g.gave_up) put(g.gave_up);
    else if (r) {
        put(in_words(r->ExceptionCode)), put(" (code "), put_num(r->ExceptionCode, 16, 8), put(")");
        if ((r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION || r->ExceptionCode == EXCEPTION_IN_PAGE_ERROR) && r->NumberParameters >= 2) {
            put(r->ExceptionInformation[0] == 1 ? "\r\n      it wrote to 0x" : r->ExceptionInformation[0] == 8 ? "\r\n      it ran what is at 0x" : "\r\n      it read from 0x");
            put_num(r->ExceptionInformation[1], 16, 1);
            if (r->ExceptionInformation[1] < 65536) put(", which is what comes of using a pointer that is NULL");
        }
    }
    put("\r\nWhere: ");
    if (r) put_place((DWORD64)(uintptr_t)r->ExceptionAddress);
    else put("see the stack");
    put("\r\nDoing: ");
    /* the note's lock is held only while it is copied; if the crashed thread died inside that, the note is read as it is */
    for (int spin = 0; spin < 1000 && InterlockedCompareExchange(&g.note_lock, 1, 0); spin++) SwitchToThread();
    g.note[NOTE - 1] = 0;
    put(g.note[0] ? g.note : "(the program left no note)");
    InterlockedExchange(&g.note_lock, 0);
    put("\r\nThread: "), put_num(g.thread_id, 10, 1);
    put("\r\n\r\nStack, innermost first:\r\n");
    if (g.e) put_stack(g.e->ContextRecord);

    MEMORYSTATUSEX mem = {.dwLength = sizeof mem};
    SYSTEM_INFO si;
    GetNativeSystemInfo(&si);
    GlobalMemoryStatusEx(&mem);
    put("\r\nThis PC: "), put_num(si.dwNumberOfProcessors, 10, 1), put(" processors, "), put_num(mem.ullTotalPhys >> 20, 10, 1), put(" MB of memory, ");
    put_num(mem.ullAvailPhys >> 20, 10, 1), put(" MB free; Windows build ");
    put_num(*(const DWORD *)(uintptr_t)0x7FFE0260, 10, 1); /* where Windows keeps its build number for every program to read */
    put("\r\n");

    if (g.log[0]) {
        put("\r\nThe last lines of the log:\r\n");
        HANDLE f = CreateFileW(g.log, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
        LARGE_INTEGER size, from;
        DWORD got = 0;
        if (f != INVALID_HANDLE_VALUE && GetFileSizeEx(f, &size)) {
            from.QuadPart = size.QuadPart > LOG_TAIL ? size.QuadPart - LOG_TAIL : 0;
            SetFilePointerEx(f, from, NULL, FILE_BEGIN);
            if (!ReadFile(f, g.tail, LOG_TAIL, &got, NULL)) got = 0;
            g.tail[got] = 0;
            const char *start = g.tail;
            if (from.QuadPart) { /* from the first whole line */
                while (*start && *start != '\n') start++;
                if (*start) start++;
            }
            put(start);
        } else put("  (it could not be read)\r\n");
        if (f != INVALID_HANDLE_VALUE) CloseHandle(f);
    }

    memcpy(path + ext, L".txt", 5 * sizeof(wchar_t));
    HANDLE f = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f != INVALID_HANDLE_VALUE) {
        DWORD wrote;
        WriteFile(f, g.text, (DWORD)g.len, &wrote, NULL);
        FlushFileBuffers(f);
        CloseHandle(f);
    }
    if (!g.no_dump) { /* after the text: if this goes wrong too, the text is there */
        memcpy(path + ext, L".dmp", 5 * sizeof(wchar_t));
        f = CreateFileW(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (f != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION info = {g.thread_id, g.e, FALSE};
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, (MINIDUMP_TYPE)(MiniDumpNormal | MiniDumpWithThreadInfo | MiniDumpWithUnloadedModules),
                              g.e ? &info : NULL, NULL, NULL);
            CloseHandle(f);
        }
    }
}
static DWORD WINAPI reporter(LPVOID arg) {
    (void)arg;
    for (;;) {
        WaitForSingleObject(g.wake, INFINITE);
        write_report();
        SetEvent(g.done);
    }
    return 0;
}
/* Called on the thread that crashed: hands over to the reporter and waits for it. */
static void report(EXCEPTION_POINTERS *e, const char *gave_up) {
    if (!InterlockedCompareExchange(&g.on, 1, 1) || InterlockedExchange(&g.busy, 1)) return;
    g.e = e, g.gave_up = gave_up, g.thread_id = GetCurrentThreadId();
    SetEvent(g.wake);
    WaitForSingleObject(g.done, 30000);
    /* busy stays set: one report for one death */
}
static LONG WINAPI crashed(EXCEPTION_POINTERS *e) {
    report(e, NULL);
    if (g.quiet) TerminateProcess(GetCurrentProcess(), e->ExceptionRecord->ExceptionCode);
    return g.before ? g.before(e) : EXCEPTION_CONTINUE_SEARCH;
}
/* abort() does not pass by the place above, so it is given a stack of its own to report. */
static void gave_up(const char *why) {
    CONTEXT c;
    EXCEPTION_RECORD r = {0};
    EXCEPTION_POINTERS e = {&r, &c};
    RtlCaptureContext(&c);
    report(&e, why);
    if (g.quiet) TerminateProcess(GetCurrentProcess(), 3);
}
static void on_abort(int sig) {
    (void)sig;
    gave_up("the program ended itself (abort): it ran out of memory, or found something that must never be");
}
static void on_bad_parameter(const wchar_t *expr, const wchar_t *fn, const wchar_t *file, unsigned line, uintptr_t reserved) {
    (void)expr, (void)fn, (void)file, (void)line, (void)reserved;
    gave_up("a function of the C library was called with something it can't work with");
    abort();
}

/* The .txt of every report in folder, oldest first: their names sort by time. */
static void reports(ck_list *out, const char *folder) {
    ck_files files = {0};
    if (ck_list_folder(&files, folder))
        for (size_t i = 0; i < files.n; i++)
            if (!files.v[i].is_dir && ck_starts(files.v[i].name, "crash ") && ck_has_ext(files.v[i].name, ".txt")) ck_list_add(out, files.v[i].name);
    ck_files_free(&files);
    ck_sort_texts(out->v, out->n);
}

bool ck_crash_watch(const char *folder, const ck_crash_how *how) {
    static const ck_crash_how plain;
    if (!how) how = &plain;
    if (!ck_make_dirs(folder)) return false;
    InterlockedExchange(&g.on, 0);
    char *full = ck_full_path(folder), *exe = NULL;
    wchar_t *wide = ck_wide_path(full ? full : folder), *wlog = how->log ? ck_wide_path(how->log) : NULL, self[PATHS];
    bool ok = wcslen(wide) + 2 < PATHS && (!wlog || wcslen(wlog) < PATHS);
    if (ok) {
        wcscpy(g.folder, wide);
        if (g.folder[wcslen(g.folder) - 1] != L'\\') wcscat(g.folder, L"\\");
        wcscpy(g.log, wlog ? wlog : L"");
        if (GetModuleFileNameW(NULL, self, PATHS)) exe = ck_narrow(self);
        /* Where the exe asks to be loaded is in its header. Windows loads it elsewhere and changes the copy in memory
           to match, so the number has to come from the file. */
        size_t got = 0;
        char *head = exe ? ck_read_file_max(exe, 4096, &got) : NULL;
        if (!head && exe) { /* longer than that: only its start is wanted */
            FILE *f = ck_fopen(exe, "rb");
            head = ck_alloc(4096);
            got = f ? fread(head, 1, 4096, f) : 0;
            if (f) fclose(f);
        }
        g.exe = GetModuleHandleW(NULL), g.exe_base = 0;
        if (head && got >= sizeof(IMAGE_DOS_HEADER)) {
            const IMAGE_DOS_HEADER *dos = (const void *)head;
            const IMAGE_NT_HEADERS64 *nt = (const void *)(head + dos->e_lfanew);
            if (dos->e_magic == IMAGE_DOS_SIGNATURE && dos->e_lfanew > 0 && (size_t)dos->e_lfanew + sizeof *nt <= got && nt->Signature == IMAGE_NT_SIGNATURE
                && nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC)
                g.exe_base = nt->OptionalHeader.ImageBase;
        }
        free(head);
        ck_copy(g.about, sizeof g.about, how->about ? how->about : exe ? ck_name(exe) : "The program");
        g.quiet = how->quiet, g.no_dump = how->no_dump;
    } else ck_fail("The path of %s is too long for crash reports", folder);
    free(exe), free(wide), free(wlog);

    ck_list old = {0};
    if (ok) reports(&old, full ? full : folder);
    for (size_t i = 0, keep = how->keep > 0 ? (size_t)how->keep : 5; i + keep < old.n; i++) { /* the oldest go */
        char *txt = ck_join(full ? full : folder, old.v[i]), *dmp = ck_with_ext(txt, ".dmp");
        ck_remove(txt), ck_remove(dmp);
        free(txt), free(dmp);
    }
    ck_list_free(&old);
    free(full);
    if (!ok) return false;

    if (!g.thread) { /* once: the thread that will write, and the places a dying program passes */
        g.wake = CreateEventW(NULL, FALSE, FALSE, NULL), g.done = CreateEventW(NULL, FALSE, FALSE, NULL);
        g.thread = CreateThread(NULL, 256 << 10, reporter, NULL, 0, NULL);
        g.before = SetUnhandledExceptionFilter(crashed);
        signal(SIGABRT, on_abort);
        _set_invalid_parameter_handler(on_bad_parameter);
#ifdef _UCRT /* Qt's older gcc links the C library that has no such switch */
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT); /* no window of the C library's own on top */
#endif
        LoadLibraryW(L"dbghelp.dll"); /* now, not while crashing */
    }
    /* A stack that ran out leaves the crashed thread only what is set aside here to call for help with. */
    ULONG spare = 64 << 10;
    SetThreadStackGuarantee(&spare);
    InterlockedExchange(&g.on, g.thread != NULL);
    return g.thread != NULL || ck_fail("Can't start the thread that writes crash reports");
}
void ck_crash_note(const char *fmt, ...) {
    char text[NOTE * 3], cut[NOTE];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    ck_copy(cut, sizeof cut, text); /* cut between characters */
    while (InterlockedCompareExchange(&g.note_lock, 1, 0)) YieldProcessor();
    memcpy(g.note, cut, sizeof cut);
    InterlockedExchange(&g.note_lock, 0);
}
char *ck_crash_newest(const char *folder) {
    ck_list all = {0};
    reports(&all, folder);
    char *newest = all.n ? ck_join(folder, all.v[all.n - 1]) : NULL;
    ck_list_free(&all);
    return newest;
}
