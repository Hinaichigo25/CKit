/* ckgpu.c - see ckgpu.h. */
#include "ckgpu.h"

#include "ckpath.h"
#include "ckthread.h"
#include "ort.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

static ck_lock lock; /* for all below */
static bool looked, have_card;
static char ort_dir[1024], cudnn_dir[1024], cuda_dir[1024], missing[80]; /* "" for none; they don't change once looked */
static char card_id[96];

/* ---------------------------------------------------------------- finding */

static char *env(const char *name) { /* caller frees; NULL if not set or empty */
    wchar_t *w = ck_wide(name);
    DWORD n = GetEnvironmentVariableW(w, NULL, 0);
    wchar_t *v = n ? ck_alloc(n * sizeof *v) : NULL;
    char *s = v && GetEnvironmentVariableW(w, v, n) && *v ? ck_narrow(v) : NULL;
    free(v), free(w);
    return s;
}
static bool holds(const char *dir, const char *file) {
    char *p = ck_join(dir, file);
    bool ok = ck_is_file(p);
    free(p);
    return ok;
}
/* *found becomes a\b if it is still NULL and that folder has the file. */
static void look(char **found, const char *a, const char *b, const char *file) {
    if (*found || !a) return;
    char *dir = *b ? ck_join(a, b) : ck_strdup(a);
    if (holds(dir, file)) *found = dir;
    else free(dir);
}
/* The numbers in "v12.9" or "9.17", for comparing */
static int version_of(const char *name) {
    if (*name == 'v' || *name == 'V') name++;
    char *dot;
    int major = (int)strtol(name, &dot, 10);
    return major * 1000 + (*dot == '.' ? atoi(dot + 1) : 0);
}
/* The newest version in base that starts with `major` (any for 0) and has the file in its subfolder. For cuDNN the
   subfolder has one more level, a folder for each CUDA it is for. */
static void look_installed(char **found, const char *base, int major, const char *sub, const char *file) {
    ck_files f = {0};
    int best = -1;
    if (*found || !ck_list_folder(&f, base)) return;
    for (size_t i = 0; i < f.n; i++) {
        int v = f.v[i].is_dir ? version_of(f.v[i].name) : -1;
        if (v <= best || (major && v / 1000 != major)) continue;
        char *dir = *sub ? ck_join(f.v[i].path, sub) : ck_strdup(f.v[i].path), *here = NULL;
        look(&here, dir, "", file);
        if (!here && !major) look_installed(&here, dir, 12, "", file);
        free(dir);
        if (here) free(*found), *found = here, best = v;
    }
    ck_files_free(&f);
}
static void settle(char out[1024], char *dir) { /* takes dir over */
    char *full = dir ? ck_full_path(dir) : NULL;
    if (full) ck_copy(out, 1024, full);
    free(full), free(dir);
}
static void find(const char *native) {
    char *exe = ck_exe_folder(), *programs = env("ProgramW6432"), *set = env("CUDA_PATH"), *ort = NULL, *cudnn = NULL, *cuda = NULL;
    if (!programs) programs = ck_strdup("C:\\Program Files");
    const char *file = "onnxruntime.dll";
    look(&ort, exe, "onnxruntime", file), look(&ort, exe, "", file), look(&ort, native, "onnxruntime\\lib", file);
    char *base = ck_join(programs, "NVIDIA\\CUDNN");
    file = "cudnn64_9.dll";
    look(&cudnn, exe, "cudnn", file), look(&cudnn, exe, "", file);
    look(&cudnn, native, "cudnn\\bin\\x64", file), look(&cudnn, native, "cudnn\\bin", file);
    look_installed(&cudnn, base, 0, "bin", file);
    free(base);
    base = ck_join(programs, "NVIDIA GPU Computing Toolkit\\CUDA");
    file = "cudart64_12.dll";
    look(&cuda, exe, "cuda", file), look(&cuda, exe, "", file);
    look_installed(&cuda, base, 12, "bin", file);
    for (int v = 30; v >= 0 && !cuda; v--) { /* installed somewhere else */
        char name[32];
        CK_FMT(name, "CUDA_PATH_V12_%d", v);
        char *dir = env(name);
        look(&cuda, dir, "bin", file), free(dir);
    }
    look(&cuda, set, "bin", file);
    settle(ort_dir, ort), settle(cudnn_dir, cudnn), settle(cuda_dir, cuda);
    free(base), free(exe), free(programs), free(set);
}

/* ---------------------------------------------------------------- telling everyone */

/* A program can have three copies of its environment: Windows' own, and one in each C library that is loaded. ONNX Runtime
   and CUDA read the newer library's (ucrtbase), MinGW programs may use the older one. */
static void set_env(const char *name, const char *value) {
    wchar_t *n = ck_wide(name), *v = ck_wide(value);
    SetEnvironmentVariableW(n, v);
    static const wchar_t *const libs[] = {L"ucrtbase.dll", L"msvcrt.dll"};
    for (int i = 0; i < 2; i++) {
        HMODULE lib = i ? GetModuleHandleW(libs[i]) : LoadLibraryExW(libs[i], NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
        FARPROC p = lib ? GetProcAddress(lib, "_wputenv_s") : NULL;
        int (__cdecl *put)(const wchar_t *, const wchar_t *);
        memcpy(&put, &p, sizeof put);
        if (put) put(n, v);
    }
    free(n), free(v);
}
/* These folders first, then what was on PATH without them. */
static void put_on_path(const ck_list *dirs) {
    ck_text path = {0};
    for (size_t i = 0; i < dirs->n; i++) ck_addf(&path, "%s%s", i ? ";" : "", dirs->v[i]);
    char *old = env("PATH");
    for (const char *p = old ? old : ""; *p;) {
        size_t n = strcspn(p, ";"), len = n;
        while (len && (p[len - 1] == '\\' || p[len - 1] == '/')) len--;
        char *one = ck_strndup(p, len);
        bool ours = false;
        for (size_t i = 0; i < dirs->n && !ours; i++) ours = ck_same_path(one, dirs->v[i]);
        if (n && !ours) ck_addc(&path, ';'), ck_addn(&path, p, n);
        free(one);
        p += n + (p[n] == ';');
    }
    set_env("PATH", ck_cstr(&path));
    free(old), ck_text_free(&path);
}
static void add_dir(ck_list *dirs, const char *dir) {
    char *full = *dir ? ck_full_path(dir) : NULL;
    bool there = !full;
    for (size_t i = 0; !there && i < dirs->n; i++) there = ck_same_path(dirs->v[i], full);
    if (!there) ck_list_add(dirs, full);
    free(full);
}
/* Stays loaded: whoever asks for the name later gets this one. If it won't load, ONNX Runtime says why when it needs it. */
static void load(const char *dir, const char *name) {
    char *p = ck_join(dir, name);
    wchar_t *w = ck_wide(p);
    LoadLibraryExW(w, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    free(p), free(w);
}

bool ck_gpu_setup(const ck_gpu_how *how) {
    static const ck_gpu_how plain;
    if (!how) how = &plain;
    ck_lock_take(&lock);
    if (!looked) {
        looked = true;
        find(how->native ? how->native : CKIT_NATIVE_DIR);
        ck_list dirs = {0};
        add_dir(&dirs, ort_dir), add_dir(&dirs, cudnn_dir), add_dir(&dirs, cuda_dir);
        for (const char *const *m = how->more; m && *m; m++) add_dir(&dirs, *m);
        if (how->strict) SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
        for (size_t i = 0; i < dirs.n; i++) {
            wchar_t *w = ck_wide(dirs.v[i]);
            AddDllDirectory(w);
            free(w);
        }
        if (dirs.n) put_on_path(&dirs);
        ck_list_free(&dirs);
        /* what the CUDA side of ONNX Runtime is linked to, each before those that need it */
        static const char *const cuda[] = {"cudart64_12.dll", "cublasLt64_12.dll", "cublas64_12.dll"};
        for (int i = 0; *cuda_dir && *ort_dir && i < 3; i++) load(cuda_dir, cuda[i]);
        if (*cudnn_dir && *ort_dir) load(cudnn_dir, "cudnn64_9.dll");
        if (*ort_dir) ort_set_dll_dir(ort_dir);
        ck_text t = {0};
        if (!*ort_dir) ck_add(&t, ", ONNX Runtime");
        if (!*cudnn_dir) ck_add(&t, ", cuDNN 9");
        if (!*cuda_dir) ck_add(&t, ", the CUDA 12 runtime");
        if (t.len) CK_COPY(missing, t.p + 2);
        ck_text_free(&t);
    }
    ck_lock_give(&lock);
    const char *m = missing;
    return !*m || ck_fail("Can't use the graphics card: %s %s missing", m, strchr(m, ',') ? "are" : "is");
}
ck_gpu_folders ck_gpu_found(void) {
    ck_lock_take(&lock);
    ck_gpu_folders f = {ort_dir, cudnn_dir, cuda_dir};
    ck_lock_give(&lock);
    return f;
}

/* ---------------------------------------------------------------- the cards, through nvml.dll of NVIDIA's driver */

static struct {
    bool asked, ok;
    int (*init)(void);
    int (*count)(unsigned *n);
    int (*at)(unsigned i, void **card);
    int (*name)(void *card, char *out, unsigned cap);
    int (*id)(void *card, char *out, unsigned cap);
    int (*memory)(void *card, unsigned long long out[3]); /* all, free, used */
} nvml;
static bool get(HMODULE lib, const char *name, void *fn) { /* not a cast: gcc warns of those between kinds of function */
    FARPROC p = GetProcAddress(lib, name);
    memcpy(fn, &p, sizeof p);
    return p != NULL;
}
static bool ask_driver(void) {
    if (nvml.asked) return nvml.ok;
    nvml.asked = true;
    HMODULE lib = LoadLibraryExW(L"nvml.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!lib) { /* where older drivers have it */
        char *programs = env("ProgramW6432"), *p = ck_join(programs ? programs : "C:\\Program Files", "NVIDIA Corporation\\NVSMI\\nvml.dll");
        wchar_t *w = ck_wide(p);
        lib = LoadLibraryExW(w, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
        free(programs), free(p), free(w);
    }
    nvml.ok = lib && get(lib, "nvmlInit_v2", &nvml.init) && get(lib, "nvmlDeviceGetCount_v2", &nvml.count) && get(lib, "nvmlDeviceGetHandleByIndex_v2", &nvml.at) &&
              get(lib, "nvmlDeviceGetName", &nvml.name) && get(lib, "nvmlDeviceGetUUID", &nvml.id) && get(lib, "nvmlDeviceGetMemoryInfo", &nvml.memory) && nvml.init() == 0;
    return nvml.ok;
}
static size_t cards(ck_gpu *out, size_t max) {
    unsigned n = 0;
    size_t found = 0;
    if (!ask_driver() || nvml.count(&n)) return 0;
    for (unsigned i = 0; i < n && found < max; i++) {
        void *card;
        ck_gpu g = {0};
        unsigned long long m[3] = {0};
        if (nvml.at(i, &card) || nvml.name(card, g.name, sizeof g.name) || nvml.id(card, g.id, sizeof g.id)) continue;
        if (!nvml.memory(card, m)) g.memory = (int64_t)m[0], g.used = (int64_t)m[2];
        out[found++] = g;
    }
    return found;
}
enum { MOST = 32 };
size_t ck_gpus(ck_gpu *out, size_t max) {
    ck_lock_take(&lock);
    size_t n = cards(out, max);
    ck_lock_give(&lock);
    return n;
}
bool ck_gpu_use(const char *want) {
    ck_gpu g[MOST];
    ck_lock_take(&lock);
    size_t n = cards(g, MOST), best = 0;
    bool named = false;
    for (size_t i = 0; i < n && !named; i++) {
        named = want && *want && ck_find_nocase(g[i].name, want);
        if (named || g[i].memory > g[best].memory) best = i;
    }
    have_card = n > 0;
    if (n) CK_COPY(card_id, g[best].id), set_env("CUDA_VISIBLE_DEVICES", card_id);
    ck_lock_give(&lock);
    return n || ck_fail("There is no NVIDIA graphics card in this PC, or its driver is missing");
}
void ck_gpu_none(void) {
    ck_lock_take(&lock);
    have_card = false;
    set_env("CUDA_VISIBLE_DEVICES", "-1");
    ck_lock_give(&lock);
}
bool ck_gpu_chosen(ck_gpu *out) {
    ck_gpu g[MOST];
    ck_lock_take(&lock);
    size_t n = have_card ? cards(g, MOST) : 0;
    bool found = false;
    for (size_t i = 0; i < n && !found; i++)
        if (!strcmp(g[i].id, card_id)) *out = g[i], found = true;
    ck_lock_give(&lock);
    return found;
}
