/* cksecret.c - see cksecret.h. */
#include "cksecret.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <wincrypt.h>

enum { MOST = 64 << 20 };

void ck_secret_wipe(void *p, size_t n) {
    if (p) SecureZeroMemory(p, n);
}
void ck_secret_forget(char *text) {
    if (!text) return;
    ck_secret_wipe(text, strlen(text));
    free(text);
}
/* What Windows gave, as memory of our own with a 0 behind it; Windows' copy is wiped and given back. */
static void *ours(DATA_BLOB *b, size_t *out_len) {
    char *p = ck_alloc((size_t)b->cbData + 1);
    memcpy(p, b->pbData, b->cbData), p[b->cbData] = 0;
    if (out_len) *out_len = b->cbData;
    SecureZeroMemory(b->pbData, b->cbData), LocalFree(b->pbData);
    return p;
}
void *ck_secret_seal(const void *data, size_t len, size_t *out_len) {
    DATA_BLOB in = {(DWORD)len, (BYTE *)(uintptr_t)data}, out = {0};
    if (len > MOST) return ck_fail("A secret can be 64 MB at most"), NULL;
    /* UI_FORBIDDEN: never a window of Windows' own asking something, which a program without a window could not answer */
    if (!CryptProtectData(&in, L"", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) return ck_fail_code(GetLastError(), "Can't encrypt the secret"), NULL;
    return ours(&out, out_len);
}
void *ck_secret_open(const void *sealed, size_t len, size_t *out_len) {
    DATA_BLOB in = {(DWORD)len, (BYTE *)(uintptr_t)sealed}, out = {0};
    if (len > MOST + 4096 || !CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out))
        return ck_fail("It was not saved by this Windows account on this PC, or it is damaged"), NULL;
    return ours(&out, out_len);
}
bool ck_secret_save(const char *path, const char *text) {
    size_t n;
    void *sealed = ck_secret_seal(text, strlen(text), &n);
    bool ok = sealed && ck_replace_file(path, sealed, n);
    free(sealed);
    return ok;
}
char *ck_secret_load(const char *path) {
    size_t n, got;
    if (!ck_is_file(path)) return ck_fail("%s", ""), NULL;
    char *sealed = ck_read_file_max(path, MOST + 4096, &n), *text = NULL;
    if (sealed) text = ck_secret_open(sealed, n, &got);
    if (sealed && !text) {
        char *why = ck_strdup(ck_error());
        ck_fail_why(why, "Can't read the secret in %s", path);
        free(why);
    }
    if (text && strlen(text) != got) ck_secret_wipe(text, got), free(text), text = NULL, ck_fail("The secret in %s is not text", path);
    free(sealed);
    return text;
}
