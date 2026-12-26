#include "ort.h"
#include "ckhash.h"
#include "ckpath.h"
#include "onnxruntime_c_api.h"
#include "onnxruntime_session_options_config_keys.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cpuid.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct ort_session {
    OrtSession *handle;
    char *device;
    char *path;
    bool shrink_gpu_arena;
};

static SRWLOCK g_api_lock = SRWLOCK_INIT;
static char g_dll_dir[MAX_PATH * 4];
static HMODULE g_ort_lib = NULL;
static const OrtApi *g_api = NULL;
static OrtEnv *g_env = NULL;
static OrtMemoryInfo *g_cpu_info = NULL;
static char g_ort_version[128];
static ort_log_fn g_logger = NULL;
static void *g_logger_ud = NULL;

static _Thread_local char g_last_err[1024];

static void set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_last_err, sizeof(g_last_err), fmt, ap);
    va_end(ap);
}

const char *ort_last_error(void) {
    return g_last_err;
}

static void log_msg(int level, const char *fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    ort_log_fn fn = g_logger;
    void *ud = g_logger_ud;
    if (fn) {
        fn(level, buf, ud);
    } else if (level >= 1) {
        fprintf(stderr, "ort: %s\n", buf);
    }
}

void ort_set_logger(ort_log_fn fn, void *userdata) {
    AcquireSRWLockExclusive(&g_api_lock);
    g_logger = fn;
    g_logger_ud = userdata;
    ReleaseSRWLockExclusive(&g_api_lock);
}

void ort_set_dll_dir(const char *utf8_dir) {
    AcquireSRWLockExclusive(&g_api_lock);
    if (utf8_dir) {
        snprintf(g_dll_dir, sizeof(g_dll_dir), "%s", utf8_dir);
    } else {
        g_dll_dir[0] = '\0';
    }
    ReleaseSRWLockExclusive(&g_api_lock);
}

static wchar_t *utf8_to_wide(const char *utf8) {
    if (!utf8) return NULL;
    int need = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (need <= 0) return NULL;
    wchar_t *w = (wchar_t *)malloc((size_t)need * sizeof(wchar_t));
    if (!w) return NULL;
    if (MultiByteToWideChar(CP_UTF8, 0, utf8, -1, w, need) <= 0) {
        free(w);
        return NULL;
    }
    return w;
}

static int file_exists_utf8(const char *path) {
    if (!path || !path[0]) return 0;
    wchar_t *w = utf8_to_wide(path);
    if (!w) return 0;
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

static char *dup_str(const char *s) {
    if (!s) return NULL;
    size_t n = strlen(s);
    char *p = (char *)malloc(n + 1);
    if (p) memcpy(p, s, n + 1);
    return p;
}

static const char *app_name_fallback(char *buf, size_t cap) {
    DWORD n = GetModuleFileNameA(NULL, buf, (DWORD)cap);
    if (n == 0 || n >= cap) {
        snprintf(buf, cap, "ckit_app");
        return buf;
    }
    const char *slash = strrchr(buf, '\\');
    const char *fslash = strrchr(buf, '/');
    const char *base = buf;
    if (slash && (!fslash || slash > fslash)) base = slash + 1;
    else if (fslash) base = fslash + 1;
    return base;
}

static int check_status(OrtStatus *st, const char *what) {
    if (!st) return 0;
    const char *msg = g_api->GetErrorMessage(st);
    set_error("%s: %s", what, msg ? msg : "unknown error");
    g_api->ReleaseStatus(st);
    return -1;
}

static int ensure_api(void) {
    AcquireSRWLockExclusive(&g_api_lock);
    if (g_api) {
        ReleaseSRWLockExclusive(&g_api_lock);
        return 0;
    }

    char dll_path[MAX_PATH * 4 + 32];
    if (g_dll_dir[0] != '\0') {
        size_t len = strlen(g_dll_dir);
        char sep = (g_dll_dir[len - 1] == '\\' || g_dll_dir[len - 1] == '/') ? '\0' : '\\';
        if (sep) snprintf(dll_path, sizeof(dll_path), "%s\\onnxruntime.dll", g_dll_dir);
        else snprintf(dll_path, sizeof(dll_path), "%sonnxruntime.dll", g_dll_dir);
    } else {
        snprintf(dll_path, sizeof(dll_path), "onnxruntime.dll");
    }

    wchar_t *wdll = utf8_to_wide(dll_path);
    if (!wdll) {
        set_error("cannot convert dll path to UTF-16: %s", dll_path);
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }

    HMODULE lib = LoadLibraryW(wdll);
    free(wdll);
    if (!lib) {
        set_error("cannot load %s (missing, or a dependency is; err=%lu)",
                  dll_path, (unsigned long)GetLastError());
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }

    typedef const OrtApiBase *(ORT_API_CALL *get_base_fn)(void);
    FARPROC proc = GetProcAddress(lib, "OrtGetApiBase");
    if (!proc) {
        set_error("OrtGetApiBase not exported by %s", dll_path);
        FreeLibrary(lib);
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }
    get_base_fn get_base = NULL;
    memcpy(&get_base, &proc, sizeof(get_base));

    const OrtApiBase *base = get_base();
    if (!base) {
        set_error("OrtGetApiBase returned NULL from %s", dll_path);
        FreeLibrary(lib);
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }

    const char *ver = base->GetVersionString ? base->GetVersionString() : "unknown";
    snprintf(g_ort_version, sizeof(g_ort_version), "%s", ver ? ver : "unknown");

    const OrtApi *a = base->GetApi(ORT_API_VERSION);
    if (!a) {
        set_error("onnxruntime %s does not support API version %d",
                  g_ort_version, ORT_API_VERSION);
        FreeLibrary(lib);
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }

    g_ort_lib = lib;
    g_api = a;

    char name_buf[MAX_PATH];
    const char *app = app_name_fallback(name_buf, sizeof(name_buf));
    if (check_status(g_api->CreateEnv(ORT_LOGGING_LEVEL_ERROR, app, &g_env), "CreateEnv") != 0) {
        g_api = NULL;
        FreeLibrary(g_ort_lib);
        g_ort_lib = NULL;
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }
    if (check_status(g_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &g_cpu_info),
                     "CreateCpuMemoryInfo") != 0) {
        g_api->ReleaseEnv(g_env);
        g_env = NULL;
        g_api = NULL;
        FreeLibrary(g_ort_lib);
        g_ort_lib = NULL;
        ReleaseSRWLockExclusive(&g_api_lock);
        return -1;
    }

    log_msg(0, "ONNX Runtime %s loaded from %s",
            g_ort_version, g_dll_dir[0] ? g_dll_dir : ".");
    ReleaseSRWLockExclusive(&g_api_lock);
    return 0;
}

const char *ort_version_string(void) {
    if (ensure_api() != 0) {
        return NULL;
    }
    return g_ort_version;
}

ort_session_config ort_session_config_default(void) {
    ort_session_config cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.conv_algo_search = "HEURISTIC";
    return cfg;
}

static OrtSession *create_session_internal(
    const char *path,
    bool cuda,
    const char *conv_search,
    const ort_kv_opt *extra,
    size_t n_extra,
    int device_id,
    int threads,
    GraphOptimizationLevel level,
    const char *save_to) { /* a file for the optimised model, or NULL; its weights go beside it, into "weights.bin" */

    OrtSessionOptions *opts = NULL;
    OrtSession *sess = NULL;
    if (check_status(g_api->CreateSessionOptions(&opts), "CreateSessionOptions") != 0) {
        return NULL;
    }

    if (check_status(g_api->SetSessionGraphOptimizationLevel(opts, level),
                     "SetSessionGraphOptimizationLevel") != 0) {
        g_api->ReleaseSessionOptions(opts);
        return NULL;
    }
    if (save_to) {
        wchar_t *w = utf8_to_wide(save_to);
        int bad = !w || check_status(g_api->SetOptimizedModelFilePath(opts, w), "SetOptimizedModelFilePath") != 0 ||
                  check_status(g_api->AddSessionConfigEntry(opts, kOrtSessionOptionsOptimizedModelExternalInitializersFileName, "weights.bin"), "AddSessionConfigEntry") != 0;
        free(w);
        if (bad) {
            g_api->ReleaseSessionOptions(opts);
            return NULL;
        }
    }
    if (threads > 0) {
        if (check_status(g_api->SetIntraOpNumThreads(opts, threads), "SetIntraOpNumThreads") != 0) {
            g_api->ReleaseSessionOptions(opts);
            return NULL;
        }
    }

    if (cuda) {
        OrtCUDAProviderOptionsV2 *cu = NULL;
        if (check_status(g_api->CreateCUDAProviderOptions(&cu), "CreateCUDAProviderOptions") != 0) {
            g_api->ReleaseSessionOptions(opts);
            return NULL;
        }
        char dev_buf[32];
        snprintf(dev_buf, sizeof(dev_buf), "%d", device_id);
        const char *search = (conv_search && conv_search[0]) ? conv_search : "HEURISTIC";

        size_t total = 5 + n_extra;
        const char **keys = (const char **)malloc(total * sizeof(char *));
        const char **vals = (const char **)malloc(total * sizeof(char *));
        if (!keys || !vals) {
            free(keys);
            free(vals);
            g_api->ReleaseCUDAProviderOptions(cu);
            g_api->ReleaseSessionOptions(opts);
            set_error("out of memory");
            return NULL;
        }
        keys[0] = "device_id";                 vals[0] = dev_buf;
        keys[1] = "cudnn_conv_algo_search";    vals[1] = search;
        keys[2] = "use_tf32";                  vals[2] = "0";
        keys[3] = "do_copy_in_default_stream"; vals[3] = "1";
        keys[4] = "arena_extend_strategy";     vals[4] = "kSameAsRequested";
        for (size_t i = 0; i < n_extra; i++) {
            keys[5 + i] = extra[i].key;
            vals[5 + i] = extra[i].value;
        }

        int rc = check_status(g_api->UpdateCUDAProviderOptions(cu, keys, vals, total),
                              "UpdateCUDAProviderOptions");
        free(keys);
        free(vals);
        if (rc == 0) {
            rc = check_status(g_api->SessionOptionsAppendExecutionProvider_CUDA_V2(opts, cu),
                              "append CUDA provider");
        }
        g_api->ReleaseCUDAProviderOptions(cu);
        if (rc != 0) {
            g_api->ReleaseSessionOptions(opts);
            return NULL;
        }
    }

    wchar_t *wpath = utf8_to_wide(path);
    if (!wpath) {
        g_api->ReleaseSessionOptions(opts);
        set_error("cannot convert model path to UTF-16");
        return NULL;
    }
    char what[512];
    snprintf(what, sizeof(what), "CreateSession(%s)", path ? path : "");
    int rc = check_status(g_api->CreateSession(g_env, wpath, opts, &sess), what);
    free(wpath);
    g_api->ReleaseSessionOptions(opts);
    return rc == 0 ? sess : NULL;
}

/* ---- The folder of optimised models. Each has a folder of its own, named after the model's path and the options, with
   model.onnx, weights.bin and made_from.txt: a line about who made it, then size, date and path of every file it was
   made from. It is put together under another name and renamed when it is whole and on the disk. ---- */

static OrtSession *plain_open(const char *path, bool cuda, const ort_session_config *cfg, const char *save_to) {
    static const GraphOptimizationLevel levels[] = {ORT_ENABLE_ALL, ORT_ENABLE_EXTENDED, ORT_ENABLE_BASIC, ORT_DISABLE_ALL};
    GraphOptimizationLevel level = levels[(unsigned)cfg->optimize < 4 ? cfg->optimize : 0];
    return cuda ? create_session_internal(path, true, cfg->conv_algo_search, cfg->cuda_options, cfg->num_cuda_options, cfg->device_id, cfg->intra_op_threads, level, save_to)
                : create_session_internal(path, false, NULL, NULL, 0, 0, cfg->intra_op_threads, level, save_to);
}
static OrtSession *open_copy(const char *model, bool cuda, const ort_session_config *cfg) {
    ort_session_config as_it_is = *cfg;
    as_it_is.optimize = ORT_OPT_NONE; /* all of that is done */
    return plain_open(model, cuda, &as_it_is, NULL);
}
static char *copy_folder(const char *path, bool cuda, const ort_session_config *cfg) {
    ck_text t = {0};
    char *full = ck_full_path(path), *low = ck_lower(full ? full : path);
    ck_addf(&t, "%s\n%d %d", low, (int)cfg->optimize, (int)cuda);
    if (cuda) {
        ck_addf(&t, "\n%s", cfg->conv_algo_search ? cfg->conv_algo_search : "");
        for (size_t i = 0; i < cfg->num_cuda_options; i++) ck_addf(&t, "\n%s=%s", cfg->cuda_options[i].key, cfg->cuda_options[i].value);
    }
    uint8_t sum[CK_SHA1];
    char hex[2 * CK_SHA1 + 1];
    ck_sha1(t.p, t.len, sum), ck_hex(sum, sizeof sum, hex);
    char *folder = ck_join(cfg->optimized_dir, hex);
    ck_text_free(&t), free(full), free(low);
    return folder;
}
/* The first line: all that has to be the same for the copy to fit. */
static void add_maker(ck_text *t) {
    unsigned r[12] = {0}; /* the processor's name: the optimisations pick its layout of the data */
    for (unsigned i = 0; i < 3; i++) __get_cpuid(0x80000002u + i, &r[i * 4], &r[i * 4 + 1], &r[i * 4 + 2], &r[i * 4 + 3]);
    ck_addf(t, "1, ONNX Runtime %s, %.48s, ", g_ort_version, (const char *)r);
}
static void add_sizes(ck_text *t, const char *folder) { /* the rest of that line: one cut short is noticed */
    char *model = ck_join(folder, "model.onnx"), *weights = ck_join(folder, "weights.bin");
    ck_addf(t, "%lld, %lld\n", (long long)ck_file_size(model), (long long)ck_file_size(weights));
    free(model), free(weights);
}
static void add_source(ck_text *t, const char *path) {
    ck_addf(t, "%lld %lld %s\n", (long long)ck_file_size(path), (long long)ck_file_time(path), path);
}
/* The model, and the files its weights are in. Those are named in it as "location", then the name; reading all of the
   format for that would be much code, and a file too many does no harm. */
static bool add_sources(ck_text *t, const char *path) {
    static const char mark[] = "\x0A\x08location\x12";
    enum { MARK = sizeof mark - 1, NAME = 1024, PIECE = 1 << 20 };
    FILE *f = ck_fopen(path, "rb");
    if (!f) return false;
    add_source(t, path);
    char *folder = ck_folder(path), *buf = ck_alloc(PIECE + MARK + NAME);
    ck_list seen = {0};
    size_t have = 0;
    for (bool more = true; more;) {
        size_t got = fread(buf + have, 1, PIECE + MARK + NAME - have, f);
        have += got, more = got > 0;
        size_t end = more ? have - (have < MARK + NAME ? have : MARK + NAME) : have; /* a name that begins before end is there whole */
        for (char *p = buf, *q; p < buf + end && (q = memchr(p, mark[0], (size_t)(buf + end - p))); p = q + 1) {
            if ((size_t)(buf + have - q) < MARK + 2 || memcmp(q, mark, MARK)) continue;
            const unsigned char *n = (const unsigned char *)q + MARK;
            size_t len = n[0] < 128 ? n[0] : (n[0] & 127u) | (size_t)n[1] << 7, skip = n[0] < 128 ? 1 : 2;
            if (!len || len >= NAME - 2 || MARK + skip + len > (size_t)(buf + have - q)) continue;
            char *name = ck_strndup((const char *)n + skip, len);
            if (!strpbrk(name, "\r\n") && !ck_list_has(&seen, name)) {
                char *file = ck_join(folder, name);
                ck_list_add(&seen, name), add_source(t, file);
                free(file);
            }
            free(name);
        }
        memmove(buf, buf + end, have - end), have -= end;
    }
    bool ok = !ferror(f);
    fclose(f), free(folder), free(buf), ck_list_free(&seen);
    return ok;
}
/* Is what folder holds made from what is on the disk now, by this ONNX Runtime, on this processor? *bad: it is, and it
   did not open. */
static bool copy_fits(const char *folder, const char *path, bool *bad) {
    char *list = ck_join(folder, "made_from.txt"), *text = ck_read_file(list, NULL);
    ck_text now = {0};
    *bad = text && ck_starts(text, "bad ");
    char *p = text ? text + (*bad ? 4 : 0) : NULL;
    add_maker(&now);
    if (!*bad) add_sizes(&now, folder); /* a bad one has no files any more */
    bool ok = p && ck_starts(p, now.p), first = true;
    for (char *line = ok ? strchr(p, '\n') + 1 : NULL, *nl; ok && line && (nl = strchr(line, '\n')); line = nl + 1) {
        *nl = 0;
        const char *file = strchr(line, ' ');
        file = file ? strchr(file + 1, ' ') : NULL;
        ck_text_clear(&now);
        if (file) add_source(&now, file + 1);
        ok = file && now.len && now.len - 1 == strlen(line) && !memcmp(now.p, line, now.len - 1) && (!first || ck_same_path(file + 1, path));
        first = false;
    }
    ok = ok && !first;
    ck_text_free(&now), free(list), free(text);
    return ok;
}
static bool on_disk(const char *folder, const char *name) { /* so that the lights going out can't leave zeros in it */
    char *path = ck_join(folder, name);
    wchar_t *w = utf8_to_wide(path);
    HANDLE h = w ? CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
    bool ok = h != INVALID_HANDLE_VALUE ? FlushFileBuffers(h) : GetLastError() == ERROR_FILE_NOT_FOUND; /* a small model has no weights.bin */
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    free(w), free(path);
    return ok;
}
static bool finish_copy(const char *made, const char *folder, const char *path) {
    ck_text t = {0};
    add_maker(&t), add_sizes(&t, made);
    char *list = ck_join(made, "made_from.txt");
    bool ok = add_sources(&t, path) && on_disk(made, "model.onnx") && on_disk(made, "weights.bin") && ck_write_file(list, t.p, t.len) && on_disk(made, "made_from.txt") &&
              ck_move(made, folder, false);
    ck_text_free(&t), free(list);
    return ok;
}
static void mark_bad(const char *folder, const char *model) {
    char *list = ck_join(folder, "made_from.txt"), *was = ck_read_file(list, NULL), *weights = ck_join(folder, "weights.bin");
    char *now = ck_format("bad %s", was ? was : "");
    ck_write_file(list, now, strlen(now));
    ck_remove(model), ck_remove(weights);
    free(list), free(was), free(weights), free(now);
}
static OrtSession *open_model(const char *path, bool cuda, const ort_session_config *cfg) {
    if (!cfg->optimized_dir || !cfg->optimized_dir[0] || cfg->optimize == ORT_OPT_NONE || !file_exists_utf8(path)) return plain_open(path, cuda, cfg, NULL);
    char *full = ck_full_path(path), *folder = copy_folder(path, cuda, cfg), *model = ck_join(folder, "model.onnx");
    if (!full) full = ck_strdup(path);
    OrtSession *s = NULL;
    bool bad;
    if (copy_fits(folder, full, &bad)) {
        s = bad ? NULL : open_copy(model, cuda, cfg);
        if (!s && !bad) {
            log_msg(1, "the optimised copy of %s does not open, so it is not used: %s", path, g_last_err);
            mark_bad(folder, model);
        }
    } else if (ck_remove_tree(folder)) { /* false: another program has the old one open */
        static volatile LONG count;
        char *made = ck_format("%s.%lu.%ld", folder, GetCurrentProcessId(), InterlockedIncrement(&count)), *to = ck_join(made, "model.onnx");
        if (ck_make_dirs(made) && (s = plain_open(path, cuda, cfg, to)) && !finish_copy(made, folder, full)) log_msg(0, "no optimised copy of %s was kept: %s", path, ck_error());
        ck_remove_tree(made); /* nothing is left of it unless something went wrong */
        free(made), free(to);
    }
    free(full), free(folder), free(model);
    return s ? s : plain_open(path, cuda, cfg, NULL);
}

ort_session *ort_session_open(const ort_session_config *cfg) {
    if (!cfg || !cfg->fp32_path) {
        set_error("invalid session config (fp32_path is required)");
        return NULL;
    }
    if (ensure_api() != 0) {
        return NULL;
    }

    if (cfg->use_cuda) {
        const char *p = (cfg->fp16_path && cfg->fp16_path[0] && file_exists_utf8(cfg->fp16_path))
                            ? cfg->fp16_path
                            : cfg->fp32_path;
        OrtSession *h = open_model(p, true, cfg);
        if (h) {
            ort_session *s = (ort_session *)calloc(1, sizeof(ort_session));
            if (!s) {
                g_api->ReleaseSession(h);
                set_error("out of memory");
                return NULL;
            }
            char dev[32];
            snprintf(dev, sizeof(dev), "cuda:%d", cfg->device_id);
            s->handle = h;
            s->device = dup_str(dev);
            s->path = dup_str(p);
            s->shrink_gpu_arena = cfg->shrink_gpu_arena;
            return s;
        }
        if (cfg->require_cuda) {
            return NULL;
        }
        log_msg(1, "CUDA session for %s failed, using CPU: %s", p, g_last_err);
    }

    OrtSession *h = open_model(cfg->fp32_path, false, cfg);
    if (!h) {
        return NULL;
    }
    ort_session *s = (ort_session *)calloc(1, sizeof(ort_session));
    if (!s) {
        g_api->ReleaseSession(h);
        set_error("out of memory");
        return NULL;
    }
    s->handle = h;
    s->device = dup_str("cpu");
    s->path = dup_str(cfg->fp32_path);
    s->shrink_gpu_arena = false;
    return s;
}

void ort_session_close(ort_session *s) {
    if (!s) return;
    if (s->handle && g_api) {
        g_api->ReleaseSession(s->handle);
    }
    free(s->device);
    free(s->path);
    free(s);
}

const char *ort_session_device(const ort_session *s) {
    return s && s->device ? s->device : "";
}

const char *ort_session_path(const ort_session *s) {
    return s && s->path ? s->path : "";
}

float ort_half_to_float(uint16_t h) {
    uint32_t sign = ((uint32_t)h & 0x8000u) << 16;
    uint32_t e = ((uint32_t)h >> 10) & 0x1Fu;
    uint32_t m = (uint32_t)h & 0x3FFu;
    uint32_t bits;
    if (e == 0) {
        if (m == 0) {
            bits = sign;
        } else {
            uint32_t ex = 127u - 15u + 1u;
            while ((m & 0x400u) == 0) {
                m <<= 1;
                ex--;
            }
            bits = sign | (ex << 23) | ((m & 0x3FFu) << 13);
        }
    } else if (e == 31) {
        bits = sign | 0x7F800000u | (m << 13);
    } else {
        bits = sign | ((e + 127u - 15u) << 23) | (m << 13);
    }
    float f;
    memcpy(&f, &bits, sizeof(f));
    return f;
}

void ort_half_to_float_array(const uint16_t *src, float *dst, size_t n) {
    for (size_t i = 0; i < n; i++) {
        dst[i] = ort_half_to_float(src[i]);
    }
}

int ort_session_run_raw(
    ort_session *s,
    const char *const *input_names,
    const ort_tensor *inputs,
    size_t num_inputs,
    const char *const *output_names,
    size_t num_outputs,
    ort_raw_output_cb on_output,
    void *userdata) {

    if (!s || !s->handle) {
        set_error("session is closed");
        return -1;
    }
    if ((num_inputs > 0 && (!input_names || !inputs)) ||
        (num_outputs > 0 && !output_names) || !on_output) {
        set_error("invalid arguments to ort_session_run_raw");
        return -1;
    }

    OrtValue **in_vals = num_inputs ? (OrtValue **)calloc(num_inputs, sizeof(OrtValue *)) : NULL;
    OrtValue **out_vals = num_outputs ? (OrtValue **)calloc(num_outputs, sizeof(OrtValue *)) : NULL;
    OrtRunOptions *ro = NULL;
    int rc = 0;

    if ((num_inputs && !in_vals) || (num_outputs && !out_vals)) {
        set_error("out of memory");
        rc = -1;
        goto cleanup;
    }

    if (s->shrink_gpu_arena && s->device && strncmp(s->device, "cuda:", 5) == 0) {
        char shrink_val[64];
        snprintf(shrink_val, sizeof(shrink_val), "gpu:%s", s->device + 5);
        if (check_status(g_api->CreateRunOptions(&ro), "CreateRunOptions") != 0 ||
            check_status(g_api->AddRunConfigEntry(ro, "memory.enable_memory_arena_shrinkage", shrink_val),
                         "AddRunConfigEntry") != 0) {
            rc = -1;
            goto cleanup;
        }
    }

    for (size_t i = 0; i < num_inputs; i++) {
        const ort_tensor *t = &inputs[i];
        size_t expected = 1;
        for (size_t d = 0; d < t->ndim; d++) {
            if (t->shape[d] < 0) {
                set_error("input %s: negative dimension", input_names[i]);
                rc = -1;
                goto cleanup;
            }
            expected *= (size_t)t->shape[d];
        }
        if (t->count != expected) {
            set_error("input %s: shape/data mismatch", input_names[i]);
            rc = -1;
            goto cleanup;
        }
        ONNXTensorElementDataType dt = (t->kind == ORT_TK_INT64)
            ? ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64
            : ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT;
        size_t elem_sz = (t->kind == ORT_TK_INT64) ? sizeof(int64_t) : sizeof(float);
        void *data_ptr = expected > 0 ? t->data : NULL;
        if (check_status(g_api->CreateTensorWithDataAsOrtValue(
                g_cpu_info, data_ptr, expected * elem_sz,
                t->shape, t->ndim, dt, &in_vals[i]), "CreateTensor") != 0) {
            rc = -1;
            goto cleanup;
        }
    }

    if (check_status(g_api->Run(
            s->handle, ro, input_names, (const OrtValue *const *)in_vals, num_inputs,
            output_names, num_outputs, out_vals), "Run") != 0) {
        rc = -1;
        goto cleanup;
    }

    for (size_t k = 0; k < num_outputs; k++) {
        OrtTensorTypeAndShapeInfo *info = NULL;
        if (check_status(g_api->GetTensorTypeAndShape(out_vals[k], &info),
                         "GetTensorTypeAndShape") != 0) {
            rc = -1;
            goto cleanup;
        }
        size_t nd = 0;
        if (check_status(g_api->GetDimensionsCount(info, &nd), "GetDimensionsCount") != 0) {
            g_api->ReleaseTensorTypeAndShapeInfo(info);
            rc = -1;
            goto cleanup;
        }
        int64_t stack_dims[16];
        int64_t *dims = nd <= 16 ? stack_dims : (int64_t *)malloc(nd * sizeof(int64_t));
        if (nd > 0 && !dims) {
            g_api->ReleaseTensorTypeAndShapeInfo(info);
            set_error("out of memory");
            rc = -1;
            goto cleanup;
        }
        if (nd > 0 && check_status(g_api->GetDimensions(info, dims, nd), "GetDimensions") != 0) {
            if (dims != stack_dims) free(dims);
            g_api->ReleaseTensorTypeAndShapeInfo(info);
            rc = -1;
            goto cleanup;
        }
        ONNXTensorElementDataType et = ONNX_TENSOR_ELEMENT_DATA_TYPE_UNDEFINED;
        if (check_status(g_api->GetTensorElementType(info, &et), "GetTensorElementType") != 0) {
            if (dims != stack_dims) free(dims);
            g_api->ReleaseTensorTypeAndShapeInfo(info);
            rc = -1;
            goto cleanup;
        }
        g_api->ReleaseTensorTypeAndShapeInfo(info);

        ort_output_elem elem = ORT_OE_OTHER;
        if (et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT) elem = ORT_OE_FLOAT32;
        else if (et == ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT16) elem = ORT_OE_FLOAT16;
        else if (et == ONNX_TENSOR_ELEMENT_DATA_TYPE_INT64) elem = ORT_OE_INT64;

        void *ptr = NULL;
        if (check_status(g_api->GetTensorMutableData(out_vals[k], &ptr),
                         "GetTensorMutableData") != 0) {
            if (dims != stack_dims) free(dims);
            rc = -1;
            goto cleanup;
        }
        on_output(k, elem, dims, nd, ptr, userdata);
        if (dims != stack_dims) free(dims);
    }

cleanup:
    if (ro) g_api->ReleaseRunOptions(ro);
    for (size_t i = 0; i < num_inputs; i++) {
        if (in_vals[i]) g_api->ReleaseValue(in_vals[i]);
    }
    for (size_t i = 0; i < num_outputs; i++) {
        if (out_vals[i]) g_api->ReleaseValue(out_vals[i]);
    }
    free(in_vals);
    free(out_vals);
    return rc;
}

typedef struct run_copy_ctx {
    const char *const *output_names;
    ort_tensor *out_tensors;
    size_t num_outputs;
    int err;
} run_copy_ctx;

static void copy_output_cb(
    size_t index,
    ort_output_elem elem,
    const int64_t *shape,
    size_t ndim,
    const void *data,
    void *userdata) {

    run_copy_ctx *ctx = (run_copy_ctx *)userdata;
    if (ctx->err || index >= ctx->num_outputs) return;

    size_t count = 1;
    for (size_t d = 0; d < ndim; d++) {
        count *= (size_t)shape[d];
    }

    ort_tensor *dst = &ctx->out_tensors[index];
    memset(dst, 0, sizeof(*dst));
    if (ndim > 0) {
        dst->shape = (int64_t *)malloc(ndim * sizeof(int64_t));
        if (!dst->shape) {
            set_error("out of memory");
            ctx->err = -1;
            return;
        }
        memcpy(dst->shape, shape, ndim * sizeof(int64_t));
    }
    dst->ndim = ndim;
    dst->count = count;

    switch (elem) {
    case ORT_OE_FLOAT32:
        dst->kind = ORT_TK_FLOAT32;
        if (count > 0) {
            dst->data = malloc(count * sizeof(float));
            if (!dst->data) {
                set_error("out of memory");
                ctx->err = -1;
                return;
            }
            memcpy(dst->data, data, count * sizeof(float));
        }
        break;
    case ORT_OE_FLOAT16:
        dst->kind = ORT_TK_FLOAT32;
        if (count > 0) {
            dst->data = malloc(count * sizeof(float));
            if (!dst->data) {
                set_error("out of memory");
                ctx->err = -1;
                return;
            }
            ort_half_to_float_array((const uint16_t *)data, (float *)dst->data, count);
        }
        break;
    case ORT_OE_INT64:
        dst->kind = ORT_TK_INT64;
        if (count > 0) {
            dst->data = malloc(count * sizeof(int64_t));
            if (!dst->data) {
                set_error("out of memory");
                ctx->err = -1;
                return;
            }
            memcpy(dst->data, data, count * sizeof(int64_t));
        }
        break;
    case ORT_OE_OTHER:
        set_error("output %s: unsupported element type", ctx->output_names[index]);
        ctx->err = -1;
        break;
    }
}

int ort_session_run(
    ort_session *s,
    const char *const *input_names,
    const ort_tensor *inputs,
    size_t num_inputs,
    const char *const *output_names,
    ort_tensor *out_tensors,
    size_t num_outputs) {

    if (num_outputs > 0 && !out_tensors) {
        set_error("out_tensors is NULL");
        return -1;
    }
    for (size_t i = 0; i < num_outputs; i++) {
        memset(&out_tensors[i], 0, sizeof(ort_tensor));
    }

    run_copy_ctx ctx = {output_names, out_tensors, num_outputs, 0};
    int rc = ort_session_run_raw(s, input_names, inputs, num_inputs,
                                 output_names, num_outputs, copy_output_cb, &ctx);
    if (rc != 0 || ctx.err != 0) {
        for (size_t i = 0; i < num_outputs; i++) {
            ort_tensor_free(&out_tensors[i]);
        }
        return -1;
    }
    return 0;
}

void ort_tensor_free(ort_tensor *t) {
    if (!t) return;
    free(t->shape);
    free(t->data);
    memset(t, 0, sizeof(*t));
}
