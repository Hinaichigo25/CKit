/* ckgpu.h - getting an NVIDIA card ready for ONNX Runtime (ort.h, ckembed.h): the DLLs it needs are found, and the card is
   chosen. Target ckit::gpu.

       if (!ck_gpu_setup(NULL)) note(ck_error());        Can't use the graphics card: cuDNN 9 is missing
       ck_gpu_use("RTX 5080");                           only this card from now on; it is then device 0
       ck_embed *e = ck_embed_open(models, &(ck_embed_how){.gpu = true});

   Call both early, before anything opens a model. Without a card, or with something missing, models still run on the
   processor, as long as ONNX Runtime itself is there. Any thread may call these. */
#ifndef CKIT_CKGPU_H
#define CKIT_CKGPU_H

#include "base.h"

/* ---- the DLLs: onnxruntime.dll, cuDNN 9 (cudnn64_9.dll) and the CUDA 12 runtime (cudart64_12.dll, cuBLAS)

   Each is looked for beside the program first (in "onnxruntime", "cudnn" or "cuda" there, then in its own folder), then in
   `native`, then where NVIDIA's installers put it. Of several CUDA 12 the newest is taken: ONNX Runtime can't use the
   cuBLAS of an old one, nor CUDA 13. The folders found go first on this program's PATH, ort_set_dll_dir is told, and
   the CUDA and cuDNN DLLs are loaded from there right away, so that no others of the same name can come first. ---- */

typedef struct {
    const char *native;      /* a folder with onnxruntime\lib and cudnn\bin in it; NULL for CKit's own */
    const char *const *more; /* other folders for PATH and DLL searches, such as ffmpeg's, with NULL after the last; or NULL */
    bool strict;             /* from now on no DLL of the whole program comes from the current folder or from PATH: only from
                                beside it, from Windows, from the folders found and from `more`. For programs given to others */
} ck_gpu_how;
/* True when all three are there. False with what is missing in ck_error(). Only the first call looks; later ones give
   the same answer. */
bool ck_gpu_setup(const ck_gpu_how *how);

typedef struct {
    const char *ort, *cudnn, *cuda; /* the folders ck_gpu_setup found; "" for what is missing. Kept until the program ends */
} ck_gpu_folders;
ck_gpu_folders ck_gpu_found(void);

/* ---- the cards, asked of NVIDIA's driver. CUDA has an order of its own for them, so an index in this list is no
   device number for ort.h: ck_gpu_use is. ---- */

typedef struct {
    char name[96];       /* "NVIDIA GeForce RTX 5080" */
    char id[96];         /* what CUDA_VISIBLE_DEVICES takes: "GPU-..." */
    int64_t memory, used; /* bytes, and those in use by all programs right now */
} ck_gpu;
size_t ck_gpus(ck_gpu *out, size_t max); /* how many it filled in; 0 without a card or its driver */
/* This program sees only one card from now on, as device 0: the first whose name has `want` in it, capitals or not, or
   the one with the most memory if want is NULL or none has. Must come before the first model or anything else that uses
   CUDA. The programs it starts see the same. False without a card. */
bool ck_gpu_use(const char *want);
void ck_gpu_none(void);                /* it sees none, as if there were no card. Again before the first use */
bool ck_gpu_chosen(ck_gpu *out);       /* the card ck_gpu_use took, with its memory as it is now. False: none was */

#endif
