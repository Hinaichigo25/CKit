/* ckparallel.h - doing many things at once. Both return when everything is done.

   ck_parallel is for work that keeps the processor busy: it splits [0, n) over the cores.
   ck_each is for work that mostly waits (downloads, other programs, models): it does n jobs, so many at a time.

   Other threads run the function, so whatever it shares must be read-only, its own part of an array, or atomic. */
#ifndef CKIT_CKPARALLEL_H
#define CKIT_CKPARALLEL_H

#include <stddef.h>

size_t ck_cores(void); /* how many threads the processor runs at once */

/* fn gets [from, to) in pieces of `piece` items; 0 picks a size. Give a size when an item takes long (1), or when
   a piece would be done in a few microseconds (make it larger). Inside another ck_parallel it runs on that one
   thread, so nesting never piles up threads. */
void ck_parallel(size_t n, size_t piece, void (*fn)(void *ctx, size_t from, size_t to), void *ctx);

/* fn(ctx, i) for every i below n, on `threads` threads of its own (the caller is one of them), in order of i. */
void ck_each(size_t n, size_t threads, void (*fn)(void *ctx, size_t i), void *ctx);

/* Inside fn, which of the threads this is, from 0: below ck_cores() in ck_parallel, below `threads` in ck_each. No two
   threads of one call have the same number, so scratch space for each needs no lock: buffers[ck_worker()]. 0 elsewhere. */
size_t ck_worker(void);

#endif
