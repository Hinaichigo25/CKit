#define __USE_MINGW_ANSI_STDIO 1
#include "ctest.h"
#include "ckgpu.h"
#include "ckpath.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define TMP "tests/bin/gpu_tmp"

static char *env(const wchar_t *name) {
    static wchar_t v[32768];
    return GetEnvironmentVariableW(name, v, 32768) ? ck_narrow(v) : ck_strdup("");
}

CTEST_SUITE("the graphics card") {
    CTEST("the DLL folders are found, and come first") { /* made-up DLLs: they do not load, and nothing asks them to */
        CHECK(ck_make_dirs(TMP "/onnxruntime/lib") && ck_make_dirs(TMP "/cudnn/bin") && ck_make_dirs(TMP "/other"));
        CHECK(ck_write_file(TMP "/onnxruntime/lib/onnxruntime.dll", "no", 2) && ck_write_file(TMP "/cudnn/bin/cudnn64_9.dll", "no", 2));
        char *other = ck_full_path(TMP "/other"), *old = env(L"PATH"), *with = ck_format("C:\\first;%s\\;%s", other, old);
        wchar_t *w = ck_wide(with);
        SetEnvironmentVariableW(L"PATH", w);
        const char *more[] = {TMP "/other", TMP "/cudnn/bin", NULL};
        bool all = ck_gpu_setup(&(ck_gpu_how){.native = TMP, .more = more});
        ck_gpu_folders f = ck_gpu_found();
        CHECK(ck_ends(f.ort, "onnxruntime\\lib") && ck_ends(f.cudnn, "cudnn\\bin"));
        CHECK(all == (f.cuda[0] != 0)); /* that one is from NVIDIA's installer, or not there */
        if (!all) CHECK_EQ_STR(ck_error(), "Can't use the graphics card: the CUDA 12 runtime is missing");
        char *now = env(L"PATH"), *ort = ck_full_path(f.ort), *cudnn = ck_full_path(f.cudnn);
        char *want = f.cuda[0] ? ck_format("%s;%s;%s;%s;C:\\first;", ort, cudnn, f.cuda, other) : ck_format("%s;%s;%s;C:\\first;", ort, cudnn, other);
        CHECK(ck_starts(now, want));
        CHECK(!strstr(now + strlen(want), other)); /* it moved to the front */
        CHECK(!strcmp(getenv("PATH"), now));
        CHECK(ck_gpu_setup(NULL) == all && !strcmp(ck_gpu_found().ort, f.ort)); /* looked for once */
        free(w), free(other), free(old), free(with), free(now), free(ort), free(cudnn), free(want);
        ck_remove_tree(TMP);
    }
    CTEST("the cards, and one chosen") {
        ck_gpu g[8], c;
        size_t n = ck_gpus(g, 8), best = 0;
        CHECK(!ck_gpu_chosen(&c));
        if (!n) {
            CHECK(!ck_gpu_use(NULL) && ck_error()[0]);
            CTEST_SKIP("no NVIDIA card here");
        }
        for (size_t i = 0; i < n; i++) {
            CHECK(g[i].name[0] && ck_starts(g[i].id, "GPU-") && g[i].memory > 0 && g[i].used >= 0 && g[i].used <= g[i].memory);
            if (g[i].memory > g[best].memory) best = i;
        }
        CHECK(ck_gpus(g, 1) == 1);
        n = ck_gpus(g, 8);
        CHECK(ck_gpu_use(NULL) && ck_gpu_chosen(&c) && !strcmp(c.id, g[best].id));
        char *low = ck_lower(g[n - 1].name);
        CHECK(ck_gpu_use(low) && ck_gpu_chosen(&c) && !strcmp(c.name, g[n - 1].name));
        CHECK_EQ_STR(getenv("CUDA_VISIBLE_DEVICES"), c.id);
        CHECK(ck_gpu_use("no such card") && ck_gpu_chosen(&c) && !strcmp(c.id, g[best].id));
        ck_gpu_none();
        CHECK(!ck_gpu_chosen(&c) && !strcmp(getenv("CUDA_VISIBLE_DEVICES"), "-1"));
        free(low);
    }
}
CTEST_MAIN()
