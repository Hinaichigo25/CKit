/*
 * winlaunch.c - Tiny pure-Win32 root launcher for CKit applications.
 *
 * Placed in the project root (zero Qt/MinGW DLL imports) so the root stays
 * completely clean of DLLs and plugin folders. Prepends Qt/MinGW bin paths to
 * PATH and launches the real executable inside build\release\.
 *
 * With CKIT_LAUNCH_DIST it launches that one instead, if it exists and isn't older.
 * With CKIT_LAUNCH_KEEP_PATH the app gets PATH as it is.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <stdlib.h>
#include <string.h>

#ifndef CKIT_LAUNCH_TARGET
#define CKIT_LAUNCH_TARGET "build/release/app.exe"
#endif

#ifndef CKIT_LAUNCH_QT_BIN
#define CKIT_LAUNCH_QT_BIN "C:/Qt/6.8.3/mingw_64/bin"
#endif

#ifndef CKIT_LAUNCH_MINGW_BIN
#define CKIT_LAUNCH_MINGW_BIN "C:/Qt/Tools/mingw1310_64/bin"
#endif

#ifndef CKIT_LAUNCH_EXTRA_PATH
#define CKIT_LAUNCH_EXTRA_PATH ""
#endif

static wchar_t *utf8_to_wide_norm(const char *utf8) {
    if (!utf8) return NULL;
    int len = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (len <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)len * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, len) <= 0) {
        free(w);
        return NULL;
    }
    for (int i = 0; w[i]; i++) {
        if (w[i] == L'/') w[i] = L'\\';
    }
    return w;
}

static const wchar_t *skip_argv0(const wchar_t *cmd) {
    if (!cmd) return L"";
    const wchar_t *p = cmd;
    while (*p == L' ' || *p == L'\t') p++;
    if (*p == L'"') {
        p++;
        while (*p && *p != L'"') p++;
        if (*p == L'"') p++;
    } else {
        while (*p && *p != L' ' && *p != L'\t') p++;
    }
    while (*p == L' ' || *p == L'\t') p++;
    return p;
}

#ifndef CKIT_LAUNCH_KEEP_PATH
static void prepend_path(const wchar_t *qt_bin, const wchar_t *mingw_bin, const wchar_t *extra_path) {
    DWORD old_len = GetEnvironmentVariableW(L"PATH", NULL, 0);
    wchar_t *old_path = NULL;
    if (old_len > 0) {
        old_path = (wchar_t *)malloc((size_t)old_len * sizeof(wchar_t));
        if (old_path) {
            GetEnvironmentVariableW(L"PATH", old_path, old_len);
        }
    }

    size_t qlen = qt_bin ? wcslen(qt_bin) : 0;
    size_t mlen = mingw_bin ? wcslen(mingw_bin) : 0;
    size_t elen = extra_path ? wcslen(extra_path) : 0;
    size_t olen = old_path ? wcslen(old_path) : 0;

    wchar_t *new_path = (wchar_t *)malloc((qlen + mlen + elen + olen + 16) * sizeof(wchar_t));
    if (!new_path) {
        free(old_path);
        return;
    }
    new_path[0] = L'\0';
    if (elen > 0) {
        wcscat(new_path, extra_path);
        wcscat(new_path, L";");
    }
    if (qlen > 0) {
        wcscat(new_path, qt_bin);
        wcscat(new_path, L";");
    }
    if (mlen > 0) {
        wcscat(new_path, mingw_bin);
        wcscat(new_path, L";");
    }
    if (olen > 0) {
        wcscat(new_path, old_path);
    }

    SetEnvironmentVariableW(L"PATH", new_path);
    free(new_path);
    free(old_path);
}
#endif

/* folder\rel; NULL if out of memory. */
static wchar_t *in_folder(const wchar_t *folder, const char *rel) {
    wchar_t *r = utf8_to_wide_norm(rel);
    wchar_t *p = r ? (wchar_t *)malloc((wcslen(folder) + wcslen(r) + 2) * sizeof(wchar_t)) : NULL;
    if (p) {
        wcscpy(p, folder);
        wcscat(p, L"\\");
        wcscat(p, r);
    }
    free(r);
    return p;
}

/* When the file was last written, 0 if there is no such file. */
static ULONGLONG written(const wchar_t *path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!path || !GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    if (a.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) return 0;
    return (ULONGLONG)a.ftLastWriteTime.dwHighDateTime << 32 | a.ftLastWriteTime.dwLowDateTime;
}

static int failed(const wchar_t *what, const wchar_t *path) {
    wchar_t msg[4608];
    wcscpy(msg, what);
    if (path) wcsncat(msg, path, 4096);
    MessageBoxW(NULL, msg, L"Launcher Error", MB_ICONERROR);
    return 1;
}

/* Nothing is freed on the way out: the program ends right after. */
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInstance, LPSTR lpCmdLine, int nCmdShow) {
    (void)hInstance;
    (void)hPrevInstance;
    (void)lpCmdLine;
    (void)nCmdShow;

    wchar_t self[4096];
    DWORD slen = GetModuleFileNameW(NULL, self, (DWORD)(sizeof(self) / sizeof(self[0])));
    if (slen == 0 || slen >= sizeof(self) / sizeof(self[0])) return failed(L"Failed to resolve launcher path.", NULL);
    wchar_t *last_slash = wcsrchr(self, L'\\');
    if (last_slash) *last_slash = L'\0';

    wchar_t *exe = in_folder(self, CKIT_LAUNCH_TARGET);
    if (!exe) return failed(L"Out of memory.", NULL);
    ULONGLONG built = written(exe);
#ifdef CKIT_LAUNCH_DIST
    wchar_t *dist = in_folder(self, CKIT_LAUNCH_DIST);
    ULONGLONG shipped = written(dist);
    if (shipped && shipped >= built) {
        exe = dist;
        built = shipped;
    }
#endif
    if (!built) return failed(L"Run build.bat first. Executable not found:\n", exe);

#ifndef CKIT_LAUNCH_KEEP_PATH
    prepend_path(utf8_to_wide_norm(CKIT_LAUNCH_QT_BIN), utf8_to_wide_norm(CKIT_LAUNCH_MINGW_BIN),
                 utf8_to_wide_norm(CKIT_LAUNCH_EXTRA_PATH));
#endif

    const wchar_t *args = skip_argv0(GetCommandLineW());
    wchar_t *cmdline = (wchar_t *)malloc((wcslen(exe) + wcslen(args) + 8) * sizeof(wchar_t));
    if (!cmdline) return failed(L"Out of memory.", NULL);
    wcscpy(cmdline, L"\"");
    wcscat(cmdline, exe);
    wcscat(cmdline, L"\"");
    if (*args) {
        wcscat(cmdline, L" ");
        wcscat(cmdline, args);
    }

    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    if (!CreateProcessW(exe, cmdline, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi))
        return failed(L"Failed to launch application:\n", exe);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return 0;
}
