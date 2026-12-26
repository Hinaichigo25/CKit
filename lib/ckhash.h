/* ckhash.h - fingerprints of data (SHA-1, SHA-256), random bytes nobody can guess, hex and Base64. Part of ckit::base.

       uint8_t sum[CK_SHA256];
       char text[2 * CK_SHA256 + 1];
       if (!ck_hash_file(CK_SHA256, path, sum)) show(ck_error());
       ck_hex(sum, sizeof sum, text);

   Windows computes them, with the processor's own instructions for it where it has them. SHA-1 is for recognising files
   and for formats that ask for it; where someone might forge data on purpose, use SHA-256. */
#ifndef CKIT_CKHASH_H
#define CKIT_CKHASH_H

#include "base.h"

enum { CK_SHA1 = 20, CK_SHA256 = 32 }; /* each is also how many bytes its result has */

void ck_sha1(const void *data, size_t len, uint8_t out[CK_SHA1]);
void ck_sha256(const void *data, size_t len, uint8_t out[CK_SHA256]);

/* The same for data that comes in pieces. */
typedef struct ck_hash ck_hash;
ck_hash *ck_hash_begin(int kind);
void ck_hash_add(ck_hash *h, const void *data, size_t len);
void ck_hash_end(ck_hash *h, uint8_t *out); /* writes the result and frees h; out may be NULL to only free it */

/* Of a whole file, read in pieces. False with the reason if it can't be read. */
bool ck_hash_file(int kind, const char *path, uint8_t *out);

/* ---- Bytes as text ---- */

void ck_hex(const void *bytes, size_t n, char *out); /* two small letters a byte and a NUL: out holds 2 * n + 1 */
/* Base64; caller frees. url: the kind for web addresses and file names, with - and _ and no = at the end. */
char *ck_base64(const void *data, size_t len, bool url);
/* Back to bytes, from either kind, with or without the = (caller frees; a NUL follows them, which len does not count).
   NULL with the reason for anything else. */
void *ck_base64_read(const char *text, size_t *len);

/* ---- Secrets. Not for games or shuffling: ckmath.h has fast random numbers that can be repeated. ---- */

void ck_secret_bytes(void *out, size_t n);
char *ck_secret_text(size_t n); /* n letters, digits, - and _, safe in a web address; caller frees */

#endif
