#include "ckhash.h"

#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include <bcrypt.h>

static void must(NTSTATUS s, const char *what) {
    if (s >= 0) return;
    fprintf(stderr, "Windows could not %s (0x%08lx)\n", what, (unsigned long)s);
    abort(); /* like running out of memory: nothing a caller could do about it */
}

/* Opening an algorithm takes far longer than a small hash, so each is opened once and kept. */
static BCRYPT_ALG_HANDLE algorithm(int kind) {
    static void *volatile kept[2];
    void *volatile *slot = &kept[kind == CK_SHA256];
    BCRYPT_ALG_HANDLE a = *slot;
    if (a) return a;
    must(BCryptOpenAlgorithmProvider(&a, kind == CK_SHA256 ? BCRYPT_SHA256_ALGORITHM : BCRYPT_SHA1_ALGORITHM, NULL, 0), "open a hash");
    void *first = InterlockedCompareExchangePointer(slot, a, NULL);
    if (first) BCryptCloseAlgorithmProvider(a, 0), a = first; /* another thread was faster */
    return a;
}

struct ck_hash {
    BCRYPT_HASH_HANDLE h;
    int kind;
};

ck_hash *ck_hash_begin(int kind) {
    ck_hash *h = ck_alloc(sizeof *h);
    h->kind = kind == CK_SHA256 ? CK_SHA256 : CK_SHA1;
    must(BCryptCreateHash(algorithm(h->kind), &h->h, NULL, 0, NULL, 0, 0), "start a hash");
    return h;
}

void ck_hash_add(ck_hash *h, const void *data, size_t len) {
    for (const uint8_t *p = data; len;) { /* Windows counts in 32 bits */
        ULONG n = len > 0x40000000 ? 0x40000000 : (ULONG)len;
        must(BCryptHashData(h->h, (PUCHAR)(uintptr_t)p, n, 0), "hash");
        p += n, len -= n;
    }
}

void ck_hash_end(ck_hash *h, uint8_t *out) {
    if (!h) return;
    if (out) must(BCryptFinishHash(h->h, out, (ULONG)h->kind, 0), "finish a hash");
    BCryptDestroyHash(h->h);
    free(h);
}

static void whole(int kind, const void *data, size_t len, uint8_t *out) {
    ck_hash *h = ck_hash_begin(kind);
    ck_hash_add(h, data, len);
    ck_hash_end(h, out);
}
void ck_sha1(const void *data, size_t len, uint8_t out[CK_SHA1]) { whole(CK_SHA1, data, len, out); }
void ck_sha256(const void *data, size_t len, uint8_t out[CK_SHA256]) { whole(CK_SHA256, data, len, out); }

bool ck_hash_file(int kind, const char *path, uint8_t *out) {
    FILE *f = ck_fopen(path, "rb");
    if (!f) return false;
    enum { PIECE = 1 << 20 };
    uint8_t *buf = ck_alloc(PIECE);
    ck_hash *h = ck_hash_begin(kind);
    setvbuf(f, NULL, _IONBF, 0); /* our megabyte is the buffer */
    for (size_t got; (got = fread(buf, 1, PIECE, f)) > 0;) ck_hash_add(h, buf, got);
    bool ok = !ferror(f);
    fclose(f), free(buf);
    ck_hash_end(h, ok ? out : NULL);
    return ok || ck_fail_why("it could not be read to its end", "Can't read %s", path);
}

/* ---------------------------------------------------------------- bytes as text */

void ck_hex(const void *bytes, size_t n, char *out) {
    static const char digits[] = "0123456789abcdef";
    const uint8_t *b = bytes;
    for (size_t i = 0; i < n; i++) out[2 * i] = digits[b[i] >> 4], out[2 * i + 1] = digits[b[i] & 15];
    out[2 * n] = '\0';
}

static const char plain_set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static const char url_set[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

char *ck_base64(const void *data, size_t len, bool url) {
    const char *set = url ? url_set : plain_set;
    const uint8_t *b = data;
    char *out = ck_alloc((len + 2) / 3 * 4 + 1), *o = out;
    size_t i = 0;
    for (; i + 3 <= len; i += 3) {
        uint32_t v = (uint32_t)b[i] << 16 | (uint32_t)b[i + 1] << 8 | b[i + 2];
        *o++ = set[v >> 18], *o++ = set[v >> 12 & 63], *o++ = set[v >> 6 & 63], *o++ = set[v & 63];
    }
    if (i < len) { /* one or two bytes are left */
        uint32_t v = (uint32_t)b[i] << 16 | (i + 1 < len ? (uint32_t)b[i + 1] << 8 : 0);
        *o++ = set[v >> 18], *o++ = set[v >> 12 & 63];
        if (i + 1 < len) *o++ = set[v >> 6 & 63];
        else if (!url) *o++ = '=';
        if (!url) *o++ = '=';
    }
    *o = '\0';
    return out;
}

static int value_of(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    return c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1;
}

void *ck_base64_read(const char *text, size_t *len) {
    size_t all = strlen(text), n = all;
    while (n && text[n - 1] == '=' && n + 2 > all) n--; /* at most two = */
    uint8_t *out = ck_alloc(n / 4 * 3 + 3), *o = out;
    uint32_t v = 0;
    /* one character alone holds less than a byte, and = is only there to fill the last four */
    bool ok = n % 4 != 1 && (n == all || all % 4 == 0);
    for (size_t i = 0; ok && i < n; i++) {
        int d = value_of(text[i]);
        if (d < 0) ok = false;
        v = v << 6 | (uint32_t)(d & 63);
        if (i % 4 == 3) *o++ = (uint8_t)(v >> 16), *o++ = (uint8_t)(v >> 8), *o++ = (uint8_t)v, v = 0;
    }
    /* the bits that are left over must be zero, or two texts would read as the same bytes */
    if (ok && n % 4 == 2) ok = !(v & 15), *o++ = (uint8_t)(v >> 4);
    if (ok && n % 4 == 3) ok = !(v & 3), *o++ = (uint8_t)(v >> 10), *o++ = (uint8_t)(v >> 2);
    if (!ok) {
        free(out);
        ck_fail("\"%.40s%s\" is not Base64", text, strlen(text) > 40 ? "..." : "");
        return NULL;
    }
    *o = 0;
    if (len) *len = (size_t)(o - out);
    return out;
}

/* ---------------------------------------------------------------- secrets */

void ck_secret_bytes(void *out, size_t n) {
    for (uint8_t *p = out; n;) {
        ULONG k = n > 0x40000000 ? 0x40000000 : (ULONG)n;
        must(BCryptGenRandom(NULL, p, k, BCRYPT_USE_SYSTEM_PREFERRED_RNG), "make random bytes");
        p += k, n -= k;
    }
}

char *ck_secret_text(size_t n) {
    char *out = ck_alloc(n + 1);
    ck_secret_bytes(out, n);
    for (size_t i = 0; i < n; i++) out[i] = url_set[out[i] & 63]; /* 64 characters: each is as likely as any other */
    out[n] = '\0';
    return out;
}
