/* cksecret.h - keys, tokens and passwords, kept so that only the person logged in to this PC can read them.
   Target ckit::secret.

       ck_secret_save(path, token);                 the file holds it encrypted
       char *token = ck_secret_load(path);          NULL if there is none, or it is not this person's
       ...
       ck_secret_forget(token);                     wiped, then freed

   Windows does the encrypting, with a key it keeps for the account (the "Data Protection API"). What that means:
   - a copy of the file is useless on another PC, and to another account on this one;
   - every program the same person runs can read it. It keeps a secret out of backups, synced folders and
     screenshots of a settings file, not away from a program that is already running as them;
   - if Windows is installed anew, or the account's password is reset by an administrator, the file can no longer
     be read. So keep only what can be got again: a token, a key, never the only copy of something.
   A secret here is text or any bytes, up to 64 MB. */
#ifndef CKIT_CKSECRET_H
#define CKIT_CKSECRET_H

#include "base.h"

/* The file is replaced as a whole: after a crash it is the old one or the new one. */
bool ck_secret_save(const char *path, const char *text);
/* Caller gives it to ck_secret_forget. NULL with ck_error() set if it can't be read; if there just is no such
   file, ck_error() is "". */
char *ck_secret_load(const char *path);
/* Wipes the text and frees it, so that it does not stay in memory that is given out again. Nothing happens for NULL. */
void ck_secret_forget(char *text);
void ck_secret_wipe(void *p, size_t n); /* zeroes, in a way the compiler may not skip */

/* The same for any bytes, without a file: for a secret that lives inside another file, such as a database.
   Both give memory the caller frees (wipe what ck_secret_open gave first); NULL with ck_error() set if it fails. */
void *ck_secret_seal(const void *data, size_t len, size_t *out_len);
void *ck_secret_open(const void *sealed, size_t len, size_t *out_len);

#endif
