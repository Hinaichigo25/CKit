/* ckembed.h - a text as a row of numbers, so that texts which mean about the same get rows that are close. Target ckit::embed.
   The model runs on this PC through ONNX Runtime (ort.h); nothing is sent anywhere. It is made for Snowflake's
   arctic-embed-m-v1.5 (768 numbers a text), and works for any BERT model exported the same way: inputs "input_ids" and
   "attention_mask", one output with a row for each text.

       ck_embed *e = ck_embed_open(models, NULL);          about a second; the model keeps half a GB until ck_embed_close
       float v[2 * CK_ARCTIC_DIM];
       if (e && ck_embed_texts(e, texts, 2, false, v, CK_ARCTIC_DIM)) ... ck_dotf(v, v + CK_ARCTIC_DIM, CK_ARCTIC_DIM) ...

   Every row comes out with length 1, so the dot product of two rows (ck_dotf in ckmath.h, or ckvec.h for many) says how
   alike they are: 1 the same, around 0 unrelated. Failures give NULL or false with the reason in ck_error().
   One ck_embed may be used by one thread at a time. */
#ifndef CKIT_CKEMBED_H
#define CKIT_CKEMBED_H

#include "base.h"

enum { CK_ARCTIC_DIM = 768 };
/* What Arctic-Embed wants in front of a question, but not in front of the texts the answer is looked for in. */
#define CK_ARCTIC_QUESTION "Represent this sentence for searching relevant passages: "

typedef struct ck_embed ck_embed;

/* Everything may be left 0, and NULL for the whole of it means the same. */
typedef struct {
    const char *model;    /* the model's file name in the folder; NULL: "arctic_embed.onnx" */
    const char *model16;  /* a half-precision copy for the graphics card, used if gpu is set and the file is there; NULL: none */
    const char *words;    /* the folder of vocab.txt (cktokens.h); NULL: the same folder */
    const char *runtime;  /* the folder of onnxruntime.dll; NULL: the same folder */
    const char *question; /* what goes in front of a question; NULL: CK_ARCTIC_QUESTION */
    const char *output;   /* the name of the model's output; NULL: "embedding" */
    size_t max;           /* the most pieces of a text that are read, the rest is cut off; 0: 512 */
    size_t batch;         /* how many texts the model gets at once; 0: 8 */
    bool gpu;             /* on an NVIDIA card if that works, else on the processor */
    const char *cache;    /* a folder for a copy of the model that opens faster (ort.h, optimized_dir), as large as the model; NULL: none */
} ck_embed_how;

bool ck_embed_there(const char *folder, const ck_embed_how *how); /* the files are there; false says which is not */
ck_embed *ck_embed_open(const char *folder, const ck_embed_how *how);
void ck_embed_close(ck_embed *e);
const char *ck_embed_device(const ck_embed *e); /* what it runs on, as ort_session_device says it */

/* n texts into out, which holds n * dim numbers: text i is at out + i * dim. question: these are questions, not the
   texts to search in. dim is what the model gives for one text (CK_ARCTIC_DIM); false if it gives another count. */
bool ck_embed_texts(ck_embed *e, const char *const *texts, size_t n, bool question, float *out, size_t dim);

#endif
