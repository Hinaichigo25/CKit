#ifndef _WIN32
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif
#endif
#endif
#include "ckhash.h"

#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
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
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#if defined(__APPLE__) || defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__)
#define CK_HAVE_ARC4RANDOM 1
#elif defined(__linux__) && defined(__has_include)
#if __has_include(<sys/random.h>)
#include <sys/random.h>
#define CK_HAVE_GETRANDOM 1
#endif
#endif

static inline uint32_t rol32(uint32_t x, int n) { return x << n | x >> (32 - n); }
static inline uint32_t ror32(uint32_t x, int n) { return x >> n | x << (32 - n); }
static inline uint32_t be32(const uint8_t *p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
static inline void put_be32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v; }

struct ck_hash {
    int kind;
    uint32_t state[8];
    uint64_t total;
    uint8_t buf[64];
    size_t used;
};

static void sha1_block(uint32_t s[5], const uint8_t b[64]) {
    uint32_t w[80];
    for (int i = 0; i < 16; i++) w[i] = be32(b + i * 4);
    for (int i = 16; i < 80; i++) w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = s[0], x = s[1], c = s[2], d = s[3], e = s[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20) f = (x & c) | (~x & d), k = 0x5A827999u;
        else if (i < 40) f = x ^ c ^ d, k = 0x6ED9EBA1u;
        else if (i < 60) f = (x & c) | (x & d) | (c & d), k = 0x8F1BBCDCu;
        else f = x ^ c ^ d, k = 0xCA62C1D6u;
        uint32_t t = rol32(a, 5) + f + e + k + w[i];
        e = d, d = c, c = rol32(x, 30), x = a, a = t;
    }
    s[0] += a, s[1] += x, s[2] += c, s[3] += d, s[4] += e;
}

static void sha256_block(uint32_t s[8], const uint8_t b[64]) {
    static const uint32_t k[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
    uint32_t w[64];
    for (int i = 0; i < 16; i++) w[i] = be32(b + i * 4);
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = ror32(w[i - 15], 7) ^ ror32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ror32(w[i - 2], 17) ^ ror32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    uint32_t a = s[0], x = s[1], c = s[2], d = s[3], e = s[4], f = s[5], g = s[6], h = s[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = ror32(e, 6) ^ ror32(e, 11) ^ ror32(e, 25);
        uint32_t ch = (e & f) ^ (~e & g);
        uint32_t t1 = h + S1 + ch + k[i] + w[i];
        uint32_t S0 = ror32(a, 2) ^ ror32(a, 13) ^ ror32(a, 22);
        uint32_t maj = (a & x) ^ (a & c) ^ (x & c);
        uint32_t t2 = S0 + maj;
        h = g, g = f, f = e, e = d + t1, d = c, c = x, x = a, a = t1 + t2;
    }
    s[0] += a, s[1] += x, s[2] += c, s[3] += d, s[4] += e, s[5] += f, s[6] += g, s[7] += h;
}

static void compress(ck_hash *h, const uint8_t b[64]) {
    if (h->kind == CK_SHA256) sha256_block(h->state, b);
    else sha1_block(h->state, b);
}

ck_hash *ck_hash_begin(int kind) {
    ck_hash *h = ck_calloc(1, sizeof *h);
    h->kind = kind == CK_SHA256 ? CK_SHA256 : CK_SHA1;
    if (h->kind == CK_SHA256) {
        static const uint32_t init[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au, 0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};
        memcpy(h->state, init, sizeof init);
    } else {
        static const uint32_t init[5] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u};
        memcpy(h->state, init, sizeof init);
    }
    return h;
}

void ck_hash_add(ck_hash *h, const void *data, size_t len) {
    const uint8_t *p = data;
    h->total += (uint64_t)len;
    if (h->used && h->used + len >= 64) {
        size_t take = 64 - h->used;
        memcpy(h->buf + h->used, p, take);
        compress(h, h->buf);
        p += take, len -= take, h->used = 0;
    }
    while (len >= 64) compress(h, p), p += 64, len -= 64;
    if (len) memcpy(h->buf + h->used, p, len), h->used += len;
}

void ck_hash_end(ck_hash *h, uint8_t *out) {
    if (!h) return;
    if (out) {
        uint64_t bits = h->total * 8;
        h->buf[h->used++] = 0x80;
        if (h->used > 56) {
            memset(h->buf + h->used, 0, 64 - h->used);
            compress(h, h->buf);
            h->used = 0;
        }
        memset(h->buf + h->used, 0, 56 - h->used);
        put_be32(h->buf + 56, (uint32_t)(bits >> 32));
        put_be32(h->buf + 60, (uint32_t)bits);
        compress(h, h->buf);
        int words = h->kind == CK_SHA256 ? 8 : 5;
        for (int i = 0; i < words; i++) put_be32(out + i * 4, h->state[i]);
    }
    free(h);
}
#endif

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
    if (!n) return;
#ifdef _WIN32
    for (uint8_t *p = out; n;) {
        ULONG k = n > 0x40000000 ? 0x40000000 : (ULONG)n;
        must(BCryptGenRandom(NULL, p, k, BCRYPT_USE_SYSTEM_PREFERRED_RNG), "make random bytes");
        p += k, n -= k;
    }
#elif defined(CK_HAVE_ARC4RANDOM)
    arc4random_buf(out, n);
#else
    uint8_t *p = out;
#ifdef CK_HAVE_GETRANDOM
    while (n) {
        ssize_t got = getrandom(p, n, 0);
        if (got > 0) {
            p += (size_t)got, n -= (size_t)got;
            continue;
        }
        if (got < 0 && errno == EINTR) continue;
        if (got < 0 && errno == ENOSYS) break; /* older kernel: fall back to /dev/urandom */
        fprintf(stderr, "could not make random bytes (%s)\n", strerror(errno));
        abort();
    }
    if (!n) return;
#endif
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "could not open /dev/urandom (%s)\n", strerror(errno));
        abort();
    }
    while (n) {
        ssize_t got = read(fd, p, n);
        if (got > 0) p += (size_t)got, n -= (size_t)got;
        else if (got < 0 && errno == EINTR) continue;
        else {
            close(fd);
            fprintf(stderr, "could not read /dev/urandom (%s)\n", strerror(errno));
            abort();
        }
    }
    close(fd);
#endif
}

char *ck_secret_text(size_t n) {
    char *out = ck_alloc(n + 1);
    ck_secret_bytes(out, n);
    for (size_t i = 0; i < n; i++) out[i] = url_set[out[i] & 63]; /* 64 characters: each is as likely as any other */
    out[n] = '\0';
    return out;
}
