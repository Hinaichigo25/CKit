/*
 * ort.h - Minimal ONNX Runtime C17 bindings with CUDA + CPU fallback.
 *
 * Dynamically loads onnxruntime.dll at runtime from the directory passed to
 * ort_set_dll_dir() (nothing links onnxruntime.lib). Compiled against the
 * ONNX Runtime 1.32 header in native/onnxruntime/include (ORT_API_VERSION 32).
 *
 * CUDA and cuDNN DLLs must already be findable (PATH / AddDllDirectory) before
 * the first CUDA session is opened.
 *
 * Thread-safe: ort_session_run() / ort_session_run_raw() may be called
 * concurrently on the same ort_session*. Error details are stored per-thread
 * and read via ort_last_error().
 */
#ifndef CKIT_ORT_H
#define CKIT_ORT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum ort_tensor_kind {
    ORT_TK_FLOAT32 = 0,
    ORT_TK_INT64 = 1
} ort_tensor_kind;

typedef struct ort_tensor {
    ort_tensor_kind kind;
    int64_t *shape;
    size_t ndim;
    void *data;      /* float* for ORT_TK_FLOAT32, int64_t* for ORT_TK_INT64 */
    size_t count;
} ort_tensor;

typedef enum ort_output_elem {
    ORT_OE_FLOAT32 = 0,
    ORT_OE_FLOAT16,
    ORT_OE_INT64,
    ORT_OE_OTHER
} ort_output_elem;

typedef struct ort_kv_opt {
    const char *key;
    const char *value;
} ort_kv_opt;

typedef enum ort_optimize {
    ORT_OPT_ALL = 0,  /* what a session gets unless told otherwise */
    ORT_OPT_EXTENDED, /* all but what is made for this one processor's layout of the data */
    ORT_OPT_BASIC,
    ORT_OPT_NONE      /* for a model that was saved optimised */
} ort_optimize;

typedef struct ort_session_config {
    const char *fp32_path;
    const char *fp16_path;          /* optional; CUDA uses fp16_path if present on disk */
    const char *conv_algo_search;   /* "EXHAUSTIVE", "HEURISTIC" (default), or "DEFAULT" */
    bool use_cuda;
    bool require_cuda;              /* fail instead of falling back to CPU */
    const ort_kv_opt *cuda_options; /* appended last, overriding defaults */
    size_t num_cuda_options;
    bool shrink_gpu_arena;          /* return CUDA arena memory after every run */
    int device_id;                  /* CUDA device index (default 0) */
    int intra_op_threads;           /* 0 = ONNX Runtime default */
    ort_optimize optimize;
    /*
     * A folder that keeps the optimised model, or NULL. Working out a large model's optimisations is most of the time
     * opening it takes: the first open saves the result there, later ones start from it. It holds a whole copy of the
     * model with its weights, also of one that has them in files of its own. A copy made from another version of the
     * model or its weights (size, date), by another ONNX Runtime or on another processor is made anew, as is one for
     * other options. Anything that goes wrong with the folder only means that the model is opened as without it.
     */
    const char *optimized_dir;
} ort_session_config;

typedef struct ort_session ort_session;

typedef void (*ort_log_fn)(int level, const char *msg, void *userdata);
/* level: 0 = info, 1 = warn, 2 = error */

typedef void (*ort_raw_output_cb)(
    size_t index,
    ort_output_elem elem,
    const int64_t *shape,
    size_t ndim,
    const void *data,
    void *userdata);

void ort_set_dll_dir(const char *utf8_dir);
void ort_set_logger(ort_log_fn fn, void *userdata);
const char *ort_last_error(void);
const char *ort_version_string(void);

ort_session_config ort_session_config_default(void);
ort_session *ort_session_open(const ort_session_config *cfg);
void ort_session_close(ort_session *s);
const char *ort_session_device(const ort_session *s);
const char *ort_session_path(const ort_session *s);

int ort_session_run_raw(
    ort_session *s,
    const char *const *input_names,
    const ort_tensor *inputs,
    size_t num_inputs,
    const char *const *output_names,
    size_t num_outputs,
    ort_raw_output_cb on_output,
    void *userdata);

/*
 * out_tensors must point to an array of num_outputs ort_tensor structs.
 * On success (0), free each element with ort_tensor_free().
 */
int ort_session_run(
    ort_session *s,
    const char *const *input_names,
    const ort_tensor *inputs,
    size_t num_inputs,
    const char *const *output_names,
    ort_tensor *out_tensors,
    size_t num_outputs);

void ort_tensor_free(ort_tensor *t);

float ort_half_to_float(uint16_t h);
void ort_half_to_float_array(const uint16_t *src, float *dst, size_t n);

#ifdef __cplusplus
}
#endif

#endif /* CKIT_ORT_H */
