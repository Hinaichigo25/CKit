/* ckaudio_out.h - the speakers, for ckaudio.c only: a thread that asks for the next frames whenever Windows wants them. */
#ifndef CKIT_CKAUDIO_OUT_H
#define CKIT_CKAUDIO_OUT_H

#include "base.h"

typedef struct {
    void (*render)(void *ctx, float *out, size_t frames); /* the next frames, stereo: frames * 2 floats */
    void (*rate)(void *ctx, int rate);                    /* the speakers changed, and with them the frames a second */
    void *ctx;
} ck_speakers_use;
typedef struct ck_speakers ck_speakers;

/* The speakers the user has chosen in Windows; *rate is their frames a second. NULL with ck_error() set if there are
   none. Other speakers chosen later are followed within a second. */
ck_speakers *ck_speakers_open(ck_speakers_use use, int *rate);
void ck_speakers_close(ck_speakers *s); /* nothing happens for NULL */

#endif
