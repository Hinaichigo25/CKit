/* ck_recycle of ckpath.h. Apart from the rest, so that only programs that use it load Windows' COM.

   The older SHFileOperation deletes for good, without a word, where there is no Recycle Bin. IFileOperation tells
   beforehand which of the two it is about to do, and can still be stopped then. */
#define COBJMACROS
#include "ckpath.h"

#include <process.h>
#include <stdlib.h>
#include <windows.h>
#include <shellapi.h>
#include <sherrors.h>
#include <shobjidl.h>

typedef struct {
    IFileOperationProgressSink sink; /* first: Windows hands this back to us */
    const wchar_t *path;
    bool no_bin;
    HRESULT hr;
} job;

typedef IFileOperationProgressSink S;
typedef IShellItem I;

static HRESULT STDMETHODCALLTYPE query(S *s, REFIID id, void **out) {
    bool ours = IsEqualIID(id, &IID_IUnknown) || IsEqualIID(id, &IID_IFileOperationProgressSink);
    *out = ours ? s : NULL;
    return ours ? S_OK : E_NOINTERFACE;
}
static ULONG STDMETHODCALLTYPE count(S *s) { return (void)s, 1; } /* it lives on recycle()'s stack */

static HRESULT STDMETHODCALLTYPE before(S *s, DWORD flags, I *i) {
    (void)i;
    if (flags & TSF_DELETE_RECYCLE_IF_POSSIBLE) return S_OK;
    ((job *)s)->no_bin = true;
    return E_ABORT;
}
static HRESULT STDMETHODCALLTYPE after(S *s, DWORD flags, I *i, HRESULT hr, I *made) {
    (void)flags, (void)i, (void)made;
    if (FAILED(hr)) ((job *)s)->hr = hr;
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE nothing(S *s) { return (void)s, S_OK; }
static HRESULT STDMETHODCALLTYPE finish(S *s, HRESULT hr) { return (void)s, (void)hr, S_OK; }
static HRESULT STDMETHODCALLTYPE pre_rename(S *s, DWORD f, I *i, LPCWSTR n) { return (void)s, (void)f, (void)i, (void)n, S_OK; }
static HRESULT STDMETHODCALLTYPE post_rename(S *s, DWORD f, I *i, LPCWSTR n, HRESULT hr, I *m) { return (void)s, (void)f, (void)i, (void)n, (void)hr, (void)m, S_OK; }
static HRESULT STDMETHODCALLTYPE pre_to(S *s, DWORD f, I *i, I *to, LPCWSTR n) { return (void)s, (void)f, (void)i, (void)to, (void)n, S_OK; }
static HRESULT STDMETHODCALLTYPE post_to(S *s, DWORD f, I *i, I *to, LPCWSTR n, HRESULT hr, I *m) { return (void)s, (void)f, (void)i, (void)to, (void)n, (void)hr, (void)m, S_OK; }
static HRESULT STDMETHODCALLTYPE post_new(S *s, DWORD f, I *to, LPCWSTR n, LPCWSTR t, DWORD a, HRESULT hr, I *m) { return (void)s, (void)f, (void)to, (void)n, (void)t, (void)a, (void)hr, (void)m, S_OK; }
static HRESULT STDMETHODCALLTYPE progress(S *s, UINT all, UINT done) { return (void)s, (void)all, (void)done, S_OK; }

static const IFileOperationProgressSinkVtbl calls = {
    .QueryInterface = query, .AddRef = count, .Release = count, .StartOperations = nothing, .FinishOperations = finish,
    .PreRenameItem = pre_rename, .PostRenameItem = post_rename, .PreMoveItem = pre_to, .PostMoveItem = post_to,
    .PreCopyItem = pre_to, .PostCopyItem = post_to, .PreDeleteItem = before, .PostDeleteItem = after,
    .PreNewItem = pre_rename, .PostNewItem = post_new, .UpdateProgress = progress, .ResetTimer = nothing,
    .PauseTimer = nothing, .ResumeTimer = nothing};

/* In a thread of its own, as Windows wants COM set up one way here and the caller may have it another. */
static unsigned __stdcall recycle(void *arg) {
    job *j = arg;
    IFileOperation *op = NULL;
    IShellItem *item = NULL;
    BOOL stopped = FALSE;
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    bool com = SUCCEEDED(hr);
    if (com) hr = CoCreateInstance(&CLSID_FileOperation, NULL, CLSCTX_ALL, &IID_IFileOperation, (void **)&op);
    if (SUCCEEDED(hr)) hr = IFileOperation_SetOperationFlags(op, FOF_NO_UI | FOF_ALLOWUNDO | FOFX_RECYCLEONDELETE | FOFX_ADDUNDORECORD);
    if (SUCCEEDED(hr)) hr = SHCreateItemFromParsingName(j->path, NULL, &IID_IShellItem, (void **)&item);
    if (SUCCEEDED(hr)) hr = IFileOperation_DeleteItem(op, item, &j->sink);
    if (SUCCEEDED(hr)) hr = IFileOperation_PerformOperations(op);
    if (SUCCEEDED(hr) && SUCCEEDED(IFileOperation_GetAnyOperationsAborted(op, &stopped)) && stopped) hr = E_ABORT;
    if (SUCCEEDED(j->hr)) j->hr = hr;
    if (item) IShellItem_Release(item);
    if (op) IFileOperation_Release(op);
    if (com) CoUninitialize();
    return 0;
}

static DWORD win_code(HRESULT hr) {
    if (HRESULT_FACILITY(hr) == FACILITY_WIN32) return HRESULT_CODE(hr);
    switch (hr) {
    case COPYENGINE_E_SHARING_VIOLATION_SRC: return ERROR_SHARING_VIOLATION;
    case COPYENGINE_E_ACCESS_DENIED_SRC: return ERROR_ACCESS_DENIED;
    case COPYENGINE_E_PATH_NOT_FOUND_SRC: return ERROR_PATH_NOT_FOUND;
    default: return (DWORD)hr;
    }
}

bool ck_recycle(const char *path) {
    char *all = ck_full_path(path);
    if (!all) return false;
    wchar_t *test = ck_wide_path(path), *w = ck_wide(all);
    DWORD code = GetFileAttributesW(test) == INVALID_FILE_ATTRIBUTES ? GetLastError() : 0;
    job j = {.sink = {(IFileOperationProgressSinkVtbl *)&calls}, .path = w};
    if (!code) {
        HANDLE t = (HANDLE)_beginthreadex(NULL, 0, recycle, &j, 0, NULL);
        if (t) WaitForSingleObject(t, INFINITE), CloseHandle(t);
        else code = ERROR_NOT_ENOUGH_MEMORY;
    }
    if (!code && FAILED(j.hr)) code = win_code(j.hr);
    if (!code && !j.no_bin && GetFileAttributesW(test) != INVALID_FILE_ATTRIBUTES) code = ERROR_ACCESS_DENIED;
    free(test), free(w), free(all);
    if (j.no_bin) return ck_fail_why("its drive has none, or it is too big for it", "Can't put %s in the Recycle Bin", path);
    return !code || ck_fail_code(code, "Can't put %s in the Recycle Bin", path);
}
