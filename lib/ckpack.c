/* ckpack.c - see ckpack.h. The formats: RFC 1950 (zlib), 1951 (deflate), 1952 (gzip), and PKWARE's APPNOTE (zip). */
#ifdef _WIN32
#define __USE_MINGW_ANSI_STDIO 1
#else
#ifdef __APPLE__
#ifndef _DARWIN_C_SOURCE
#define _DARWIN_C_SOURCE
#endif
#else
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif
#endif
#endif
#include "ckpack.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ckmap.h"
#include "ckpath.h"
#include "ckthread.h"
#include "cktime.h"

enum { OK, BAD, TOO_BIG, NO_MEMORY };
/* Room past the end of what may come out: the fast loop writes 8 bytes at a time and looks only once per round
   whether there is space, so a round's longest output (258) and its overshoot (7) must fit. */
enum { SLACK = 272 };

/* ---- bits, lowest first ---- */
typedef struct {
    const uint8_t *p, *end;
    uint64_t v; /* the next ones; zeros past the end */
    int n;      /* how many of them are real */
} bits;

static inline void fill(bits *b) { /* at least 56, unless the data ends: enough for a length and a distance (48) */
    if (b->end - b->p >= 8) {
        uint64_t w;
        memcpy(&w, b->p, 8);
        b->v |= w << b->n;
        b->p += (63 - b->n) >> 3;
        b->n |= 56;
    } else {
        for (; b->n <= 56 && b->p < b->end; b->n += 8) b->v |= (uint64_t)*b->p++ << b->n;
    }
}
static inline bool drop(bits *b, int n) {
    if (n > b->n) return false; /* the data is cut off */
    b->v >>= n;
    b->n -= n;
    return true;
}
static inline int take(bits *b, int n) { /* -1 past the end */
    int v = (int)(b->v & ((1u << n) - 1));
    return drop(b, n) ? v : -1;
}
static inline unsigned grab(bits *b, int n) { /* when the bits are known to be there */
    unsigned v = (unsigned)(b->v & ((1u << n) - 1));
    b->v >>= n, b->n -= n;
    return v;
}

/* ---- Huffman codes ---- */
enum { FAST = 11 };
typedef struct {
    uint16_t fast[1 << FAST]; /* for codes of up to FAST bits: symbol << 4 | bits. 0: a longer one, or none */
    uint16_t count[16];       /* how many codes have this many bits */
    uint16_t symbol[288];     /* in the order of their codes */
} huff;

/* Codes with a gap are only allowed as zlib allows them: none at all, or a single one of one bit. */
static bool make_codes(huff *h, const uint8_t *lens, int n, bool gap) {
    uint16_t at[16], code = 0, next[16];
    int left = 1;
    memset(h, 0, sizeof *h);
    for (int i = 0; i < n; i++) h->count[lens[i]]++;
    int used = n - h->count[0];
    h->count[0] = 0;
    at[1] = next[1] = 0;
    for (int l = 1; l < 16; l++) {
        left = left * 2 - h->count[l];
        if (left < 0) return false;
        if (l < 15) {
            at[l + 1] = (uint16_t)(at[l] + h->count[l]);
            next[l + 1] = code = (uint16_t)((code + h->count[l]) << 1);
        }
    }
    if (left > 0 && !(gap && (used == 0 || (used == 1 && h->count[1] == 1)))) return false;
    for (int i = 0; i < n; i++) {
        int l = lens[i];
        if (!l) continue;
        h->symbol[at[l]++] = (uint16_t)i;
        if (l > FAST) continue;
        unsigned c = next[l]++, r = 0;
        for (int k = 0; k < l; k++) r |= (c >> k & 1) << (l - 1 - k); /* codes come highest bit first */
        for (; r < 1u << FAST; r += 1u << l) h->fast[r] = (uint16_t)(i << 4 | l);
    }
    return true;
}
static int long_symbol(bits *b, const huff *h) { /* a code too long for the table. -1: no such code, or cut off */
    int code = 0, first = 0, index = 0;
    for (int l = 1; l < 16; l++) {
        int n = h->count[l];
        code |= (int)(b->v >> (l - 1) & 1);
        if (code - first < n) return drop(b, l) ? h->symbol[index + code - first] : -1;
        index += n;
        first = (first + n) << 1;
        code <<= 1;
    }
    return -1;
}
static inline int symbol(bits *b, const huff *h) {
    int e = h->fast[b->v & ((1 << FAST) - 1)];
    if (e) return drop(b, e & 15) ? e >> 4 : -1;
    return long_symbol(b, h);
}

/* ---- the output ---- */
typedef struct {
    uint8_t *p;
    size_t n, cap, max; /* cap may be up to SLACK more than max; n is checked against max where it could pass it */
} outbuf;

/* Makes space for `more` bytes behind what is there, without ever holding more than max + SLACK. */
static int room(outbuf *o, size_t more) {
    if (o->cap - o->n >= more) return OK;
    size_t most = o->max + SLACK;
    if (most - o->n < more) return TOO_BIG;
    size_t cap = o->cap > most / 2 ? most : o->cap * 2;
    if (cap - o->n < more + SLACK) cap = most - o->n < more + SLACK ? most : o->n + more + SLACK;
    uint8_t *p = realloc(o->p, cap); /* not ck_alloc: a file that asks for too much must not end the program */
    if (!p) return NO_MEMORY;
    o->p = p, o->cap = cap;
    return OK;
}

/* ---- blocks ---- */
static int stored(bits *b, outbuf *o) {
    drop(b, b->n & 7);
    fill(b);
    int len = take(b, 16), check = take(b, 16);
    if (len < 0 || check < 0 || (len ^ check) != 0xffff) return BAD;
    b->p -= b->n / 8; /* whole bytes again */
    b->v = 0, b->n = 0;
    if (b->end - b->p < len) return BAD;
    if (o->n + (size_t)len > o->max) return TOO_BIG;
    int r = room(o, (size_t)len);
    if (r) return r;
    if (len) memcpy(o->p + o->n, b->p, (size_t)len);
    b->p += len, o->n += (size_t)len;
    return OK;
}

static bool read_codes(bits *b, huff *lit, huff *dist) {
    static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    uint8_t lens[320] = {0};
    fill(b);
    int nlit = take(b, 5) + 257, ndist = take(b, 5) + 1, ncode = take(b, 4) + 4;
    if (nlit < 257 || ndist < 1 || ncode < 4 || nlit > 286 || ndist > 30) return false;
    for (int i = 0; i < ncode; i++) {
        fill(b);
        int v = take(b, 3);
        if (v < 0) return false;
        lens[order[i]] = (uint8_t)v;
    }
    if (!make_codes(lit, lens, 19, false)) return false;
    memset(lens, 0, sizeof lens);
    for (int i = 0; i < nlit + ndist;) {
        fill(b);
        int s = symbol(b, lit), value = 0, times = 1;
        if (s < 0) return false;
        if (s < 16) value = s;
        else {
            int more = take(b, s == 16 ? 2 : s == 17 ? 3 : 7);
            if (more < 0 || (s == 16 && !i)) return false;
            if (s == 16) value = lens[i - 1];
            times = more + (s == 18 ? 11 : 3);
        }
        if (i + times > nlit + ndist) return false;
        memset(lens + i, value, (size_t)times);
        i += times;
    }
    if (!lens[256]) return false; /* it could never end */
    return make_codes(lit, lens, nlit, true) && make_codes(dist, lens + nlit, ndist, true);
}

static const uint16_t len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const uint8_t len_more[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint16_t dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const uint8_t dist_more[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

static int block(bits *b, outbuf *o, const huff *lit, const huff *dist) {
    for (;;) {
        /* The fast loop, where nearly all the time goes: with 8 bytes of input ahead, fill always brings 56 bits, more
           than one round can use, and with SLACK bytes of space nothing a round writes can pass the end. So nothing
           in here has to ask. */
        if (o->cap - o->n < SLACK && room(o, SLACK) == NO_MEMORY) return NO_MEMORY;
        while (b->end - b->p >= 8 && o->cap - o->n >= SLACK) {
            fill(b);
            unsigned e = lit->fast[b->v & ((1 << FAST) - 1)];
            int s;
            if (e) b->v >>= e & 15, b->n -= (int)(e & 15), s = (int)(e >> 4);
            else if ((s = long_symbol(b, lit)) < 0) return BAD;
            if (s < 256) {
                o->p[o->n++] = (uint8_t)s;
                /* most of what is packed is letters one after another: a second and third fit in the bits that are there */
                e = lit->fast[b->v & ((1 << FAST) - 1)];
                if (!e || e >> 4 >= 256) continue;
                b->v >>= e & 15, b->n -= (int)(e & 15), o->p[o->n++] = (uint8_t)(e >> 4);
                e = lit->fast[b->v & ((1 << FAST) - 1)];
                if (!e || e >> 4 >= 256) continue;
                b->v >>= e & 15, b->n -= (int)(e & 15), o->p[o->n++] = (uint8_t)(e >> 4);
                continue;
            }
            if (s == 256) return o->n > o->max ? TOO_BIG : OK;
            if (s > 285) return BAD;
            size_t len = len_base[s - 257] + grab(b, len_more[s - 257]);
            e = dist->fast[b->v & ((1 << FAST) - 1)];
            int d;
            if (e) b->v >>= e & 15, b->n -= (int)(e & 15), d = (int)(e >> 4);
            else if ((d = long_symbol(b, dist)) < 0) return BAD;
            if (d > 29) return BAD;
            size_t back = dist_base[d] + grab(b, dist_more[d]);
            if (back > o->n) return BAD;
            uint8_t *to = o->p + o->n;
            const uint8_t *from = to - back;
            if (back >= 8) {
                for (size_t i = 0; i < len; i += 8) memcpy(to + i, from + i, 8);
            } else if (back == 1) memset(to, *from, len);
            else for (size_t i = 0; i < len; i++) to[i] = from[i]; /* it repeats what it is writing */
            o->n += len;
        }
        if (o->n > o->max) return TOO_BIG;
        /* One round with every question asked: near the end of the input, or of the space that is allowed. */
        fill(b);
        int s = symbol(b, lit), r;
        if (s < 0) return BAD;
        if (s < 256) {
            if (o->n >= o->max) return TOO_BIG;
            if ((r = room(o, 1)) != OK) return r;
            o->p[o->n++] = (uint8_t)s;
            continue;
        }
        if (s == 256) return OK;
        if (s > 285) return BAD;
        int more = take(b, len_more[s - 257]), d = symbol(b, dist);
        if (more < 0 || d < 0 || d > 29) return BAD;
        int away = take(b, dist_more[d]);
        size_t len = (size_t)(len_base[s - 257] + more), back = (size_t)dist_base[d] + (size_t)away;
        if (away < 0 || back > o->n) return BAD;
        if (o->n + len > o->max) return TOO_BIG;
        if ((r = room(o, len)) != OK) return r;
        uint8_t *to = o->p + o->n;
        for (size_t i = 0; i < len; i++) to[i] = to[i - back];
        o->n += len;
    }
}

/* Unpacks one deflate stream onto the end of o. *used: how many bytes of src it was. */
static int inflate(const uint8_t *src, size_t len, outbuf *o, size_t *used) {
    bits b = {.p = src, .end = src + len};
    huff *lit = malloc(2 * sizeof *lit), *dist = lit ? lit + 1 : NULL;
    int r = lit ? OK : NO_MEMORY;
    for (int last = 0; r == OK && !last;) {
        fill(&b);
        last = take(&b, 1);
        int kind = take(&b, 2);
        if (last < 0 || kind < 0) r = BAD;
        else if (kind == 0) r = stored(&b, o);
        else if (kind == 1) {
            uint8_t lens[288], five[32];
            memset(lens, 8, 144), memset(lens + 144, 9, 112), memset(lens + 256, 7, 24), memset(lens + 280, 8, 8);
            memset(five, 5, sizeof five);
            r = make_codes(lit, lens, 288, false) && make_codes(dist, five, 32, false) ? block(&b, o, lit, dist) : BAD;
        } else r = kind == 2 && read_codes(&b, lit, dist) ? block(&b, o, lit, dist) : BAD;
    }
    free(lit);
    *used = (size_t)(b.p - src) - (size_t)(b.n / 8); /* the bytes that were read ahead are not used */
    return r;
}

/* ---- checksums ---- */
uint32_t ck_adler32(uint32_t adler, const void *data, size_t n) {
    const uint8_t *p = data;
    uint32_t a = adler & 0xffff, b = adler >> 16;
    while (n) {
        size_t part = n < 5552 ? n : 5552; /* as many as fit before b could overflow */
        n -= part;
        for (; part >= 8; part -= 8, p += 8) {
            a += p[0], b += a, a += p[1], b += a, a += p[2], b += a, a += p[3], b += a;
            a += p[4], b += a, a += p[5], b += a, a += p[6], b += a, a += p[7], b += a;
        }
        while (part--) a += *p++, b += a;
        a %= 65521, b %= 65521;
    }
    return b << 16 | a;
}
static uint32_t crc_table[8][256];
static atomic_bool crc_ready;
static ck_lock crc_lock;
static void make_crc_table(void) {
    ck_lock_take(&crc_lock);
    if (!atomic_load_explicit(&crc_ready, memory_order_relaxed)) {
        for (uint32_t i = 0; i < 256; i++) {
            uint32_t c = i;
            for (int k = 0; k < 8; k++) c = c & 1 ? 0xEDB88320u ^ c >> 1 : c >> 1;
            crc_table[0][i] = c;
        }
        for (uint32_t i = 0; i < 256; i++)
            for (int t = 1; t < 8; t++) crc_table[t][i] = crc_table[0][crc_table[t - 1][i] & 255] ^ crc_table[t - 1][i] >> 8;
        atomic_store_explicit(&crc_ready, true, memory_order_release);
    }
    ck_lock_give(&crc_lock);
}
uint32_t ck_crc32(uint32_t crc, const void *data, size_t n) {
    if (!atomic_load_explicit(&crc_ready, memory_order_acquire)) make_crc_table();
    const uint8_t *p = data;
    uint32_t c = ~crc;
    for (; n >= 8; n -= 8, p += 8) { /* eight bytes a step, each through a table of its own */
        uint32_t lo, hi;
        memcpy(&lo, p, 4), memcpy(&hi, p + 4, 4);
        lo ^= c;
        c = crc_table[7][lo & 255] ^ crc_table[6][lo >> 8 & 255] ^ crc_table[5][lo >> 16 & 255] ^ crc_table[4][lo >> 24]
            ^ crc_table[3][hi & 255] ^ crc_table[2][hi >> 8 & 255] ^ crc_table[1][hi >> 16 & 255] ^ crc_table[0][hi >> 24];
    }
    while (n--) c = crc_table[0][(c ^ *p++) & 255] ^ c >> 8;
    return ~c;
}

/* ---- the wrappers around deflate ---- */
static size_t limit(size_t max) { return !max ? (size_t)1 << 30 : max > SIZE_MAX / 4 ? SIZE_MAX / 4 : max; }
static bool start(outbuf *o, size_t max, size_t guess) {
    *o = (outbuf){.max = limit(max)};
    o->cap = (guess < 4096 ? 4096 : guess > o->max ? o->max : guess) + SLACK;
    return (o->p = malloc(o->cap)) != NULL;
}
/* Ends an unpacking: the result with a 0 behind it, or NULL and the reason. */
static void *finish(outbuf *o, int r, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (r == OK) { /* cap is always more than n, so the 0 has its place; the rest of the space is given back */
        o->p[o->n] = 0;
        uint8_t *fit = realloc(o->p, o->n + 1);
        if (out_len) *out_len = o->n;
        return fit ? fit : o->p;
    }
    free(o->p);
    if (r == TOO_BIG) ck_fail("The packed data unpacks to more than the %zu bytes that are allowed", o->max);
    else if (r == NO_MEMORY) ck_fail("There is not enough memory to unpack it");
    else ck_fail("The packed data is damaged or cut off");
    return NULL;
}
static uint32_t le32(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint32_t le16(const uint8_t *p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8; }
static uint64_t le64(const uint8_t *p) { return le32(p) | (uint64_t)le32(p + 4) << 32; }

static int zlib_into(const uint8_t *s, size_t len, outbuf *o) {
    /* packed with "deflate", a window of at most 32 KB, a header that checks out, and no dictionary */
    if (len < 6 || (s[0] & 15) != 8 || s[0] >> 4 > 7 || (s[0] << 8 | s[1]) % 31 || s[1] & 32) return BAD;
    size_t used, from = o->n;
    int r = inflate(s + 2, len - 2, o, &used);
    if (r != OK) return r;
    const uint8_t *end = s + 2 + used; /* the check at the end, highest byte first */
    if (len - 2 - used < 4) return BAD;
    uint32_t want = (uint32_t)end[0] << 24 | (uint32_t)end[1] << 16 | (uint32_t)end[2] << 8 | end[3];
    return want == ck_adler32(1, o->p + from, o->n - from) ? OK : BAD;
}
/* One gzip member. *used: its length in s. */
static int gzip_into(const uint8_t *s, size_t len, outbuf *o, size_t *used) {
    if (len < 18 || s[0] != 0x1f || s[1] != 0x8b || s[2] != 8 || s[3] & 0xe0) return BAD;
    size_t at = 10;
    if (s[3] & 4) { /* extra fields */
        if (len - at < 2) return BAD;
        size_t n = le16(s + at);
        if (len - at - 2 < n) return BAD;
        at += 2 + n;
    }
    for (int flag = 8; flag <= 16; flag <<= 1) { /* a name, then a comment: each ends with a 0 */
        if (!(s[3] & flag)) continue;
        const uint8_t *zero = memchr(s + at, 0, len - at);
        if (!zero) return BAD;
        at = (size_t)(zero - s) + 1;
    }
    if (s[3] & 2) at += 2; /* a check of the header */
    if (at > len) return BAD;
    size_t n, from = o->n;
    int r = inflate(s + at, len - at, o, &n);
    if (r != OK) return r;
    at += n;
    if (len - at < 8) return BAD;
    if (le32(s + at) != ck_crc32(0, o->p + from, o->n - from) || le32(s + at + 4) != (uint32_t)(o->n - from)) return BAD;
    *used = at + 8;
    return OK;
}
void *ck_unpack_zlib(const void *src, size_t len, size_t max, size_t *out_len) {
    outbuf o;
    if (!start(&o, max, len * 3)) return finish(&o, NO_MEMORY, out_len);
    return finish(&o, zlib_into(src, len, &o), out_len);
}
void *ck_unpack_gzip(const void *src, size_t len, size_t max, size_t *out_len) {
    const uint8_t *s = src;
    outbuf o;
    /* The last four bytes say how long it gets (for the last member, and only up to 4 GB): a good first guess, but only
       a guess. A damaged file must not make this ask for a gigabyte, so it is believed up to 8 times the packed size. */
    size_t says = len >= 18 ? le32(s + len - 4) : 0;
    if (!start(&o, max, says > len * 8 ? len * 8 : says)) return finish(&o, NO_MEMORY, out_len);
    int r = BAD;
    for (size_t used = 0; len; s += used, len -= used) {
        if (r == OK && (len < 2 || s[0] != 0x1f || s[1] != 0x8b)) break; /* what follows the last one is padding */
        if ((r = gzip_into(s, len, &o, &used)) != OK) break;
    }
    return finish(&o, r, out_len);
}
void *ck_unpack_raw(const void *src, size_t len, size_t max, size_t *out_len) {
    outbuf o;
    size_t used;
    if (!start(&o, max, len * 3)) return finish(&o, NO_MEMORY, out_len);
    return finish(&o, inflate(src, len, &o, &used), out_len);
}
void *ck_unpack(const void *src, size_t len, size_t max, size_t *out_len) {
    const uint8_t *s = src;
    return len >= 2 && s[0] == 0x1f && s[1] == 0x8b ? ck_unpack_gzip(src, len, max, out_len) : ck_unpack_zlib(src, len, max, out_len);
}
void *ck_unpack_file(const char *path, size_t max, size_t *out_len) {
    size_t n;
    if (out_len) *out_len = 0;
    char *packed = ck_read_file(path, &n);
    if (!packed) return NULL;
    void *out = ck_unpack(packed, n, max, out_len);
    if (!out) {
        char *why = ck_strdup(ck_error());
        ck_fail_why(why, "Can't unpack %s", path);
        free(why);
    }
    free(packed);
    return out;
}

/* ---- zip ---- */
typedef struct {
    ck_zip_entry e;
    uint64_t at;     /* where its local header starts */
    uint32_t crc;
    uint16_t method; /* 0 stored, 8 deflate */
    bool locked;     /* needs a password */
} entry;
struct ck_zip {
    FILE *f;            /* the file, */
    const uint8_t *mem; /* or the memory */
    uint64_t len;
    char *path;         /* for messages; "the zip data" for memory */
    entry *v;
    size_t n, cap;
};

static bool read_at(ck_zip *z, uint64_t at, void *to, size_t n) {
    if (at > z->len || z->len - at < n) return false;
    if (z->mem) return memcpy(to, z->mem + at, n), true;
#ifdef _WIN32
    return !_fseeki64(z->f, (int64_t)at, SEEK_SET) && fread(to, 1, n, z->f) == n;
#else
    return !fseeko(z->f, (off_t)at, SEEK_SET) && fread(to, 1, n, z->f) == n;
#endif
}
static bool not_zip(ck_zip *z, const char *why) { return ck_fail_why(why, "%s is not a zip file that can be read", z->path); }

static bool is_valid_utf8(const uint8_t *s, size_t n) {
    for (size_t i = 0; i < n;) {
        uint8_t c = s[i];
        if (c < 0x80) { i++; continue; }
        size_t need = c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 0;
        if (!need || i + need >= n) return false;
        uint32_t cp = c & (0x3Fu >> need);
        for (size_t k = 1; k <= need; k++) {
            if ((s[i + k] & 0xC0) != 0x80) return false;
            cp = cp << 6 | (s[i + k] & 0x3F);
        }
        if ((need == 2 && (cp < 0x800 || (cp >= 0xD800 && cp < 0xE000))) || (need == 3 && (cp < 0x10000 || cp > 0x10FFFF))) return false;
        i += need + 1;
    }
    return true;
}

static const uint16_t cp437[128] = {
    0x00C7, 0x00FC, 0x00E9, 0x00E2, 0x00E4, 0x00E0, 0x00E5, 0x00E7, 0x00EA, 0x00EB, 0x00E8, 0x00EF, 0x00EE, 0x00EC, 0x00C4, 0x00C5,
    0x00C9, 0x00E6, 0x00C6, 0x00F4, 0x00F6, 0x00F2, 0x00FB, 0x00F9, 0x00FF, 0x00D6, 0x00DC, 0x00A2, 0x00A3, 0x00A5, 0x20A7, 0x0192,
    0x00E1, 0x00ED, 0x00F3, 0x00FA, 0x00F1, 0x00D1, 0x00AA, 0x00BA, 0x00BF, 0x2310, 0x00AC, 0x00BD, 0x00BC, 0x00A1, 0x00AB, 0x00BB,
    0x2591, 0x2592, 0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557, 0x255D, 0x255C, 0x255B, 0x2510,
    0x2514, 0x2534, 0x252C, 0x251C, 0x2500, 0x253C, 0x255E, 0x255F, 0x255A, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256C, 0x2567,
    0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256B, 0x256A, 0x2518, 0x250C, 0x2588, 0x2584, 0x258C, 0x2590, 0x2580,
    0x03B1, 0x00DF, 0x0393, 0x03C0, 0x03A3, 0x03C3, 0x00B5, 0x03C4, 0x03A6, 0x0398, 0x03A9, 0x03B4, 0x221E, 0x03C6, 0x03B5, 0x2229,
    0x2261, 0x00B1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00F7, 0x2248, 0x00B0, 0x2219, 0x00B7, 0x221A, 0x207F, 0x00B2, 0x25A0, 0x00A0,
};

/* The name as UTF-8 with /. Zip files say whether a name is UTF-8; many that don't say so are anyway, and the rest
   are in the old DOS letters (code page 437). */
static char *entry_name(const uint8_t *raw, size_t n, bool says_utf8) {
    char *name = NULL;
    if (!says_utf8 && n && !is_valid_utf8(raw, n)) {
        ck_text t = {0};
        ck_reserve(&t, n * 2);
        for (size_t i = 0; i < n; i++) {
            if (raw[i] < 0x80) ck_addc(&t, (char)raw[i]);
            else ck_add_cp(&t, cp437[raw[i] - 0x80]);
        }
        name = ck_take(&t);
    } else {
        name = ck_alloc(n + 1);
        memcpy(name, raw, n), name[n] = 0;
    }
    for (char *c = name; *c; c++)
        if (*c == '\\') *c = '/';
    return name;
}

static bool ascii_ieq(const char *a, const char *b, size_t n) {
    for (size_t i = 0; i < n; i++) {
        unsigned char x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (x >= 'a' && x <= 'z') x -= 32;
        if (y >= 'a' && y <= 'z') y -= 32;
        if (x != y) return false;
    }
    return true;
}

/* Whether unpacking it under a folder stays under that folder, and Windows can make a file of that name. */
static bool safe_name(const char *name) {
    static const char *const devices[] = {"CON", "PRN", "AUX", "NUL", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                          "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9"};
    if (!*name || *name == '/') return false;
    for (const char *part = name; *part;) {
        size_t n = strcspn(part, "/");
        if (!n && part[n]) return false;                                         /* "a//b" */
        if (n && (part[n - 1] == '.' || part[n - 1] == ' ')) return false;       /* ".", "..", and what Windows cuts off silently */
        for (size_t i = 0; i < n; i++)
            if ((unsigned char)part[i] < 32 || strchr(":*?\"<>|", part[i])) return false; /* a drive, a stream, a pattern */
        size_t stem = 0;
        while (stem < n && part[stem] != '.') stem++;
        for (size_t d = 0; d < sizeof devices / sizeof *devices; d++)
            if (strlen(devices[d]) == stem && ascii_ieq(part, devices[d], stem)) return false;
        part += n + (part[n] == '/');
    }
    return true;
}
static int64_t dos_time(uint32_t date, uint32_t time) {
    ck_when w = {(int)(1980 + (date >> 9)), (int)(date >> 5 & 15), (int)(date & 31), (int)(time >> 11), (int)(time >> 5 & 63), (int)(time & 31) * 2};
    if (!ck_date_ok(w.year, w.month, w.day) || w.hour > 23 || w.minute > 59 || w.second > 59) return 0;
    return ck_from_local(w);
}
static bool read_entries(ck_zip *z) {
    /* The list of what is inside sits at the end, before a record that says where it starts. After that record may
       come a comment of up to 65535 bytes, so it is searched for from the back. */
    enum { TAIL = 22 + 65535 };
    size_t tail = z->len < TAIL ? (size_t)z->len : TAIL;
    uint8_t *t = ck_alloc(tail + 1);
    bool ok = tail >= 22 && read_at(z, z->len - tail, t, tail);
    size_t e = 0;
    bool found = false;
    for (size_t i = tail >= 22 ? tail - 22 : 0; ok && !found; i--) {
        found = le32(t + i) == 0x06054b50 && i + 22 + le16(t + i + 20) <= tail;
        if (found) e = i;
        if (!i) break;
    }
    if (!ok || !found) return free(t), not_zip(z, "it has no list of what is inside");
    uint64_t end_at = z->len - tail + e, count = le16(t + e + 10), size = le32(t + e + 12), start = le32(t + e + 16);
    bool split = le16(t + e + 4) || le16(t + e + 6) || le16(t + e + 8) != count;
    uint8_t big[56], where[20];
    /* a large zip keeps the real numbers in a second record, which a third one before this points to */
    if (end_at >= 20 && read_at(z, end_at - 20, where, 20) && le32(where) == 0x07064b50) {
        uint64_t big_at = le64(where + 8);
        bool there = read_at(z, big_at, big, 56) && le32(big) == 0x06064b50;
        if (!there && end_at >= 76) there = read_at(z, big_at = end_at - 76, big, 56) && le32(big) == 0x06064b50; /* glued behind something */
        if (there) {
            split = le32(where + 4) || le32(where + 16) > 1 || le32(big + 16) || le32(big + 20) || le64(big + 24) != le64(big + 32);
            count = le64(big + 32), size = le64(big + 40), start = le64(big + 48);
            end_at = big_at;
        }
    }
    free(t);
    if (split) return not_zip(z, "it is one part of a zip split over several files");
    if (size > end_at || start > end_at - size) return not_zip(z, "its list of what is inside is damaged");
    /* A zip glued behind something else (a program that unpacks itself) counts its places from where the zip began. */
    uint64_t shift = end_at - size - start;
    if (size > (uint64_t)1 << 31 || count > size / 46) return not_zip(z, "its list of what is inside is damaged");
    uint8_t *dir = malloc(size ? (size_t)size : 1);
    if (!dir) return ck_fail("There is not enough memory to read %s", z->path);
    ok = read_at(z, start + shift, dir, (size_t)size);
    const uint8_t *p = dir, *end = dir + size;
    for (uint64_t i = 0; ok && i < count; i++) {
        ok = end - p >= 46 && le32(p) == 0x02014b50;
        if (!ok) break;
        size_t name_len = le16(p + 28), extra_len = le16(p + 30), comment_len = le16(p + 32);
        ok = (size_t)(end - p) - 46 >= name_len + extra_len + comment_len;
        if (!ok) break;
        uint32_t flags = le16(p + 8);
        entry en = {.method = (uint16_t)le16(p + 10), .crc = le32(p + 16), .locked = flags & 1 || flags & 64};
        uint64_t packed = le32(p + 20), unpacked = le32(p + 24), at = le32(p + 42);
        int64_t exact = 0;
        bool timed = false;
        for (const uint8_t *x = p + 46 + name_len, *xend = x + extra_len; xend - x >= 4; x += 4 + le16(x + 2)) {
            size_t n = le16(x + 2);
            if ((size_t)(xend - x) - 4 < n) break;
            if (le16(x) == 0x5455 && n >= 5 && x[4] & 1) exact = (int32_t)le32(x + 5), timed = true; /* the time in UTC, to the second */
            if (le16(x) != 1) continue; /* 1: the 8-byte numbers, each there only if its 4-byte place is full */
            const uint8_t *q = x + 4, *qend = q + n;
            if (unpacked == 0xffffffffu && qend - q >= 8) unpacked = le64(q), q += 8;
            if (packed == 0xffffffffu && qend - q >= 8) packed = le64(q), q += 8;
            if (at == 0xffffffffu && qend - q >= 8) at = le64(q);
        }
        en.e.name = entry_name(p + 46, name_len, flags & 0x800);
        en.e.size = (int64_t)unpacked, en.e.packed = (int64_t)packed, en.at = at + shift;
        en.e.folder = name_len && en.e.name[strlen(en.e.name) - 1] == '/';
        en.e.changed = timed ? exact : dos_time(le16(p + 14), le16(p + 12));
        size_t plain = strlen(en.e.name) - (en.e.folder ? 1 : 0);
        char *bare = ck_strndup(en.e.name, plain);
        en.e.safe = safe_name(bare) && en.e.size >= 0 && en.e.packed >= 0;
        free(bare);
        CK_PUSH(z->v, z->n, z->cap, en);
        p += 46 + name_len + extra_len + comment_len;
    }
    free(dir);
    return ok ? true : not_zip(z, "its list of what is inside is damaged");
}
static ck_zip *opened(ck_zip *z) {
    if (read_entries(z)) return z;
    char *why = ck_strdup(ck_error());
    ck_zip_close(z);
    ck_fail("%s", why);
    free(why);
    return NULL;
}
ck_zip *ck_zip_open(const char *path) {
    FILE *f = ck_fopen(path, "rb");
    if (!f) return NULL;
    ck_zip *z = ck_calloc(1, sizeof *z);
    z->f = f, z->path = ck_strdup(path);
    int64_t len = ck_file_size(path);
    z->len = len > 0 ? (uint64_t)len : 0;
    setvbuf(f, NULL, _IOFBF, 1 << 16);
    return opened(z);
}
ck_zip *ck_zip_open_mem(const void *data, size_t len) {
    ck_zip *z = ck_calloc(1, sizeof *z);
    z->mem = data, z->len = len, z->path = ck_strdup("The zip data");
    return opened(z);
}
void ck_zip_close(ck_zip *z) {
    if (!z) return;
    if (z->f) fclose(z->f);
    for (size_t i = 0; i < z->n; i++) free((char *)(uintptr_t)z->v[i].e.name);
    free(z->v), free(z->path), free(z);
}
size_t ck_zip_count(const ck_zip *z) { return z->n; }
const ck_zip_entry *ck_zip_at(const ck_zip *z, size_t i) { return i < z->n ? &z->v[i].e : NULL; }
bool ck_zip_find(const ck_zip *z, const char *name, size_t *at) {
    char *want = ck_strdup(name);
    for (char *c = want; *c; c++)
        if (*c == '\\') *c = '/';
    size_t found = z->n;
    for (size_t i = 0; i < z->n && found == z->n; i++)
        if (!strcmp(z->v[i].e.name, want)) found = i;
    for (size_t i = 0; i < z->n && found == z->n; i++)
        if (!ck_compare_nocase(z->v[i].e.name, want)) found = i;
    free(want);
    if (found < z->n && at) *at = found;
    return found < z->n;
}
void *ck_zip_read(ck_zip *z, size_t i, size_t max, size_t *out_len) {
    if (out_len) *out_len = 0;
    if (i >= z->n) return ck_fail("%s has no entry %zu", z->path, i), NULL;
    const entry *en = &z->v[i];
    const char *name = en->e.name;
    uint8_t head[30];
    if (en->locked) return ck_fail("%s in %s needs a password", name, z->path), NULL;
    if (en->method != 0 && en->method != 8) return ck_fail("%s in %s is packed in a way that is not supported (method %d)", name, z->path, en->method), NULL;
    if ((uint64_t)en->e.size > limit(max)) return ck_fail("%s in %s unpacks to more than the %zu bytes that are allowed", name, z->path, limit(max)), NULL;
    if (!read_at(z, en->at, head, 30) || le32(head) != 0x04034b50) return ck_fail("%s in %s is damaged", name, z->path), NULL;
    uint64_t data = en->at + 30 + le16(head + 26) + le16(head + 28);
    size_t packed = (size_t)en->e.packed, size = (size_t)en->e.size;
    if (data > z->len || z->len - data < (uint64_t)en->e.packed) return ck_fail("%s in %s is cut off", name, z->path), NULL;
    /* nothing packs better than 1032 to 1: a list that claims more is wrong, and is not given the memory it asks for */
    if ((uint64_t)en->e.size / 1032 > (uint64_t)en->e.packed + 1) return ck_fail("%s in %s is damaged", name, z->path), NULL;
    const uint8_t *src = z->mem ? z->mem + data : NULL;
    uint8_t *own = NULL;
    outbuf o = {0};
    int r = OK;
    if (en->method == 0) { /* stored as it is: straight to where it goes */
        o.max = size, o.cap = size + 1, o.n = size;
        if (packed != size) r = BAD;
        else if (!(o.p = malloc(o.cap))) r = NO_MEMORY;
        else if (src) memcpy(o.p, src, size);
        else if (!read_at(z, data, o.p, size)) r = BAD;
    } else {
        if (!src && !(own = malloc(packed ? packed : 1))) r = NO_MEMORY;
        else if (!src && !read_at(z, data, own, packed)) r = BAD;
        if (r == OK) {
            size_t used;
            o.max = size, o.cap = size + SLACK; /* the list said how long it gets: more is as wrong as less */
            if (!(o.p = malloc(o.cap))) r = NO_MEMORY;
            else if ((r = inflate(src ? src : own, packed, &o, &used)) == TOO_BIG) r = BAD;
        }
        free(own);
    }
    if (r == OK && (o.n != size || ck_crc32(0, o.p, o.n) != en->crc)) r = BAD;
    if (r == OK) return finish(&o, OK, out_len);
    free(o.p);
    if (r == NO_MEMORY) ck_fail("There is not enough memory to unpack %s from %s", name, z->path);
    else ck_fail("%s in %s is damaged", name, z->path);
    return NULL;
}
bool ck_zip_save(ck_zip *z, size_t i, const char *path) {
    if (i < z->n && z->v[i].e.folder) return ck_make_dirs(path);
    size_t n;
    void *data = ck_zip_read(z, i, i < z->n ? (size_t)z->v[i].e.size + 1 : 0, &n);
    if (!data) return false;
    char *folder = ck_folder(path);
    bool ok = (!*folder || ck_make_dirs(folder)) && ck_write_file(path, data, n);
    free(folder), free(data);
    return ok;
}
bool ck_zip_unpack(ck_zip *z, const char *folder, int64_t max) {
    int64_t all = 0, most = max > 0 ? max : (int64_t)1 << 32;
    for (size_t i = 0; i < z->n; i++) {
        const entry *en = &z->v[i];
        if (!en->e.safe) return ck_fail("%s holds \"%.200s\", a name that would not stay inside the folder", z->path, en->e.name);
        if (en->locked) return ck_fail("%s needs a password", z->path);
        if (en->e.size > most - all) return ck_fail("%s unpacks to more than the %lld bytes that are allowed", z->path, (long long)most);
        all += en->e.size;
    }
    if (!ck_make_dirs(folder)) return false;
    for (size_t i = 0; i < z->n; i++) {
        char *name = ck_strdup(z->v[i].e.name);
#ifdef _WIN32
        for (char *c = name; *c; c++)
            if (*c == '/') *c = '\\';
#endif
        if (z->v[i].e.folder) name[strlen(name) - 1] = 0;
        char *path = ck_join(folder, name);
        bool ok = ck_zip_save(z, i, path);
        free(path), free(name);
        if (!ok) return false;
    }
    return true;
}

/* ================================ packing ================================

   The same two steps as every deflate packer. First, stretches that came before within the last 32768 bytes are
   written as "go back this far, copy this many" (found through a table of where each three bytes were last seen, and
   from there back through the earlier places). Then the letters and the copies are written in codes that are short
   for what is frequent, made anew for every block. */
enum { WINDOW = 32768, HASH_BITS = 15, MIN_MATCH = 3, MAX_MATCH = 258, BLOCK = 65535, TOO_FAR = 4096 };
typedef struct {
    int chain; /* how many earlier places are tried */
    int nice;  /* a copy this long is taken at once */
    int lazy;  /* with a copy shorter than this in hand, the next byte is tried too, in case it starts a longer one */
    int good;  /* with one this long in hand, a quarter of the tries will do */
} effort;
static const effort efforts[] = {[CK_PACK_NORMAL] = {128, 128, 16, 8}, [CK_PACK_FAST] = {6, 32, 0, 0}, [CK_PACK_SMALL] = {4096, 258, 258, 32}};

static const uint8_t len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const uint8_t dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const uint8_t order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

typedef struct {
    uint8_t *p;
    size_t n, cap;
    uint64_t acc; /* bits not written yet, lowest first */
    int bits;
    bool full; /* there was no memory for more: what follows is dropped */
} outbits;
typedef struct {
    const uint8_t *in;
    size_t len;
    effort e;
    outbits o;
    int32_t head[1 << HASH_BITS], prev[WINDOW];
    /* the block being gathered: what, and how often each code came up */
    uint16_t dist[BLOCK]; /* 0: a single byte */
    uint8_t what[BLOCK];  /* that byte, or the copy's length - 3 */
    uint32_t n, lit_freq[288], dist_freq[30];
    size_t from, covered; /* the block is in[from .. covered) */
    size_t base;          /* the tables hold places counted from here, so that they fit 32 bits in data of any size */
    bool store;           /* CK_PACK_NONE */
    uint8_t len_code[256], dist_code[512];
    uint16_t len_base[29], dist_base[30];
    uint16_t fix_lit[288], fix_dist[30]; /* the codes every unpacker knows without being told */
    uint8_t fix_lit_len[288], fix_dist_len[30];
} packer;

static bool need(outbits *o, size_t more) {
    if (o->full) return false;
    if (o->cap - o->n >= more + 16) return true;
    size_t least = o->n + more + 16, cap = o->cap * 2 > least ? o->cap * 2 : least;
    uint8_t *p = realloc(o->p, cap); /* not ck_alloc: data too large for this PC must not end the program */
    if (!p) p = realloc(o->p, cap = least);
    if (!p) return o->full = true, false;
    o->p = p, o->cap = cap;
    return true;
}
/* Up to 32 bits; there is always room, because need() was asked for the whole block before. */
static inline void put(outbits *o, uint32_t v, int n) {
    o->acc |= (uint64_t)v << o->bits, o->bits += n;
    if (o->bits >= 32) memcpy(o->p + o->n, &o->acc, 4), o->n += 4, o->acc >>= 32, o->bits -= 32;
}
static void to_byte(outbits *o) { /* the bits in hand, filled up to whole bytes */
    for (; o->bits > 0; o->bits -= 8, o->acc >>= 8) o->p[o->n++] = (uint8_t)o->acc;
    o->bits = 0, o->acc = 0;
}

/* Code lengths for the frequencies, none over max, as short in all as that allows (after miniz, which follows Moffat
   and Katajainen's way of doing it in place), and the codes that go with them, turned around as deflate writes them. */
static void make_lengths(const uint32_t *freq, int n, int max, uint8_t *lens, uint16_t *codes) {
    struct { uint32_t f; int at; } s[288];
    uint32_t a[288];
    int used = 0, count[33] = {0};
    for (int i = 0; i < n; i++) {
        lens[i] = 0;
        if (freq[i]) s[used].f = freq[i], s[used++].at = i;
    }
    for (int i = 1; i < used; i++) /* the rarest first; few enough for the plainest sort */
        for (int k = i; k > 0 && s[k].f < s[k - 1].f; k--) {
            uint32_t f = s[k].f;
            int at = s[k].at;
            s[k] = s[k - 1], s[k - 1].f = f, s[k - 1].at = at;
        }
    for (int i = 0; i < used; i++) a[i] = s[i].f;
    if (used == 1) a[0] = 1;
    else if (used > 1) {
        int root = 0, leaf = 2, next;
        a[0] += a[1];
        for (next = 1; next < used - 1; next++) {
            if (leaf >= used || a[root] < a[leaf]) a[next] = a[root], a[root++] = (uint32_t)next;
            else a[next] = a[leaf++];
            if (leaf >= used || (root < next && a[root] < a[leaf])) a[next] += a[root], a[root++] = (uint32_t)next;
            else a[next] += a[leaf++];
        }
        a[used - 2] = 0;
        for (next = used - 3; next >= 0; next--) a[next] = a[a[next]] + 1;
        int avail = 1, taken = 0, depth = 0;
        root = used - 2, next = used - 1;
        while (avail > 0) {
            while (root >= 0 && (int)a[root] == depth) taken++, root--;
            while (avail > taken) a[next--] = (uint32_t)depth, avail--;
            avail = 2 * taken, depth++, taken = 0;
        }
    }
    for (int i = 0; i < used; i++) count[a[i] > 32 ? 32 : a[i]]++;
    if (used > 1) { /* codes that came out too long are shortened, and others lengthened until it adds up again */
        uint32_t total = 0;
        for (int i = max + 1; i <= 32; i++) count[max] += count[i];
        for (int i = max; i > 0; i--) total += (uint32_t)count[i] << (max - i);
        while (total != 1u << max) {
            count[max]--;
            for (int i = max - 1; i > 0; i--)
                if (count[i]) {
                    count[i]--, count[i + 1] += 2;
                    break;
                }
            total--;
        }
    }
    for (int len = 1, k = used; len <= max; len++) /* the most frequent get the shortest */
        for (int c = count[len]; c > 0; c--) lens[s[--k].at] = (uint8_t)len;
    uint32_t next_code[17] = {0}, per[17] = {0}, code = 0;
    for (int i = 0; i < n; i++) per[lens[i]]++;
    per[0] = 0;
    for (int len = 1; len <= max; len++) next_code[len] = code = (code + per[len - 1]) << 1;
    for (int i = 0; i < n; i++) {
        uint32_t c = lens[i] ? next_code[lens[i]]++ : 0, r = 0;
        for (int b = 0; b < lens[i]; b++) r = r << 1 | (c >> b & 1);
        codes[i] = (uint16_t)r;
    }
}
static void pack_begin(packer *p, const void *src, size_t len, ck_pack_level level) {
    p->in = src, p->len = len, p->e = efforts[level == CK_PACK_FAST || level == CK_PACK_SMALL ? level : CK_PACK_NORMAL];
    p->o = (outbits){0}, p->n = 0, p->from = p->covered = p->base = 0, p->store = level == CK_PACK_NONE;
    memset(p->head, 0xff, sizeof p->head);
    memset(p->lit_freq, 0, sizeof p->lit_freq), memset(p->dist_freq, 0, sizeof p->dist_freq);
    int at = 0;
    for (int c = 0; c < 28; c++) {
        p->len_base[c] = (uint16_t)at;
        for (int k = 0; k < 1 << len_extra[c]; k++) p->len_code[at++] = (uint8_t)c;
    }
    p->len_code[255] = 28, p->len_base[28] = 255; /* 258 has a code to itself */
    at = 0;
    for (int c = 0; c < 16; c++) {
        p->dist_base[c] = (uint16_t)at;
        for (int k = 0; k < 1 << dist_extra[c]; k++) p->dist_code[at++] = (uint8_t)c;
    }
    at >>= 7; /* from 256 on in steps of 128 */
    for (int c = 16; c < 30; c++) {
        p->dist_base[c] = (uint16_t)(at << 7);
        for (int k = 0; k < 1 << (dist_extra[c] - 7); k++) p->dist_code[256 + at++] = (uint8_t)c;
    }
    for (int i = 0; i < 288; i++) p->fix_lit_len[i] = i < 144 ? 8 : i < 256 ? 9 : i < 280 ? 7 : 8;
    uint32_t next_code[10] = {0}, per[10] = {0}, code = 0;
    for (int i = 0; i < 288; i++) per[p->fix_lit_len[i]]++;
    for (int len = 1; len <= 9; len++) next_code[len] = code = (code + per[len - 1]) << 1;
    for (int i = 0; i < 288; i++) {
        uint32_t c = next_code[p->fix_lit_len[i]]++, r = 0;
        for (int b = 0; b < p->fix_lit_len[i]; b++) r = r << 1 | (c >> b & 1);
        p->fix_lit[i] = (uint16_t)r;
    }
    for (uint32_t i = 0; i < 30; i++) {
        uint32_t r = 0;
        for (int b = 0; b < 5; b++) r = r << 1 | (i >> b & 1);
        p->fix_dist[i] = (uint16_t)r, p->fix_dist_len[i] = 5;
    }
}
static inline int dist_code_of(const packer *p, uint32_t d) { /* d is the distance - 1 */
    return d < 256 ? p->dist_code[d] : p->dist_code[256 + (d >> 7)];
}
static void write_symbols(packer *p, const uint16_t *lit, const uint8_t *lit_len, const uint16_t *dc, const uint8_t *dc_len) {
    outbits *o = &p->o;
    for (uint32_t i = 0; i < p->n; i++) {
        if (!p->dist[i]) {
            put(o, lit[p->what[i]], lit_len[p->what[i]]);
            continue;
        }
        uint32_t l = p->what[i], d = (uint32_t)p->dist[i] - 1;
        int lc = p->len_code[l], c = dist_code_of(p, d);
        put(o, lit[257 + lc], lit_len[257 + lc]);
        if (len_extra[lc]) put(o, l - p->len_base[lc], len_extra[lc]);
        put(o, dc[c], dc_len[c]);
        if (dist_extra[c]) put(o, d - p->dist_base[c], dist_extra[c]);
    }
    put(o, lit[256], lit_len[256]);
}
/* Writes the block that was gathered, in whichever of the three ways is shortest. */
static void write_block(packer *p, bool last) {
    outbits *o = &p->o;
    size_t bytes = p->covered - p->from;
    uint8_t lit_len[288], dist_len[30], cl_len[19];
    uint16_t lit[288], dist[30], cl[19];
    p->lit_freq[256] = 1;
    /* an unpacker may refuse a table with a single code in it: there are always two */
    uint32_t dist_freq[30];
    memcpy(dist_freq, p->dist_freq, sizeof dist_freq);
    int dist_used = 0;
    for (int i = 0; i < 30; i++) dist_used += dist_freq[i] != 0;
    for (int i = 0; dist_used < 2 && i < 30; i++)
        if (!dist_freq[i]) dist_freq[i] = 1, dist_used++;
    int lit_used = 0;
    for (int i = 0; i < 286; i++) lit_used += p->lit_freq[i] != 0;
    for (int i = 0; lit_used < 2 && i < 286; i++)
        if (!p->lit_freq[i]) p->lit_freq[i] = 1, lit_used++;
    make_lengths(p->lit_freq, 286, 15, lit_len, lit);
    make_lengths(dist_freq, 30, 15, dist_len, dist);
    int nlit = 286, ndist = 30;
    while (nlit > 257 && !lit_len[nlit - 1]) nlit--;
    while (ndist > 1 && !dist_len[ndist - 1]) ndist--;
    /* the lengths of both tables in a row, with runs of the same written short */
    uint8_t all[316], run_sym[316], run_extra[316];
    int total = nlit + ndist, runs = 0;
    memcpy(all, lit_len, (size_t)nlit), memcpy(all + nlit, dist_len, (size_t)ndist);
    uint32_t cl_freq[19] = {0};
    for (int i = 0; i < total;) {
        int same = 1;
        while (i + same < total && all[i + same] == all[i]) same++;
        if (!all[i] && same >= 3) {
            int take = same > 138 ? 138 : same;
            run_sym[runs] = take <= 10 ? 17 : 18, run_extra[runs++] = (uint8_t)(take <= 10 ? take - 3 : take - 11), i += take;
        } else if (all[i] && same >= 4) {
            int take = same - 1 > 6 ? 6 : same - 1;
            run_sym[runs] = all[i], run_extra[runs++] = 0;
            run_sym[runs] = 16, run_extra[runs++] = (uint8_t)(take - 3), i += take + 1;
        } else run_sym[runs] = all[i], run_extra[runs++] = 0, i++;
    }
    for (int i = 0; i < runs; i++) cl_freq[run_sym[i]]++;
    make_lengths(cl_freq, 19, 7, cl_len, cl);
    int ncl = 19;
    while (ncl > 4 && !cl_len[order[ncl - 1]]) ncl--;

    uint64_t own = 3 + 5 + 5 + 4 + 3 * (uint64_t)ncl, fixed = 3;
    for (int i = 0; i < runs; i++) own += cl_len[run_sym[i]] + (run_sym[i] == 16 ? 2u : run_sym[i] == 17 ? 3u : run_sym[i] == 18 ? 7u : 0u);
    for (int i = 0; i < 286; i++) {
        uint64_t extra = i > 256 ? len_extra[i - 257] : 0;
        own += p->lit_freq[i] * (lit_len[i] + extra), fixed += p->lit_freq[i] * (p->fix_lit_len[i] + extra);
    }
    for (int i = 0; i < 30; i++) own += p->dist_freq[i] * (uint64_t)(dist_len[i] + dist_extra[i]), fixed += p->dist_freq[i] * (uint64_t)(5 + dist_extra[i]);
    uint64_t plain = ((uint64_t)bytes + 5 * (bytes / 65535 + 1)) * 8 + 7;

    if (p->store || (plain <= own && plain <= fixed)) { /* it does not get smaller: as it is, in pieces of up to 65535 bytes */
        size_t at = p->from;
        do {
            size_t piece = bytes > 65535 ? 65535 : bytes;
            if (!need(o, piece + 16)) break;
            put(o, last && piece == bytes, 1), put(o, 0, 2);
            to_byte(o);
            o->p[o->n++] = (uint8_t)piece, o->p[o->n++] = (uint8_t)(piece >> 8);
            o->p[o->n++] = (uint8_t)~piece, o->p[o->n++] = (uint8_t)(~piece >> 8);
            if (piece) memcpy(o->p + o->n, p->in + at, piece); /* p->in may be NULL for nothing */
            o->n += piece, at += piece, bytes -= piece;
        } while (bytes);
    } else if (need(o, (size_t)((own < fixed ? own : fixed) / 8) + 64)) {
        put(o, last, 1);
        if (fixed <= own) {
            put(o, 1, 2);
            write_symbols(p, p->fix_lit, p->fix_lit_len, p->fix_dist, p->fix_dist_len);
        } else {
            put(o, 2, 2), put(o, (uint32_t)nlit - 257, 5), put(o, (uint32_t)ndist - 1, 5), put(o, (uint32_t)ncl - 4, 4);
            for (int i = 0; i < ncl; i++) put(o, cl_len[order[i]], 3);
            for (int i = 0; i < runs; i++) {
                put(o, cl[run_sym[i]], cl_len[run_sym[i]]);
                if (run_sym[i] >= 16) put(o, run_extra[i], run_sym[i] == 16 ? 2 : run_sym[i] == 17 ? 3 : 7);
            }
            write_symbols(p, lit, lit_len, dist, dist_len);
        }
    }
    p->n = 0, p->from = p->covered;
    memset(p->lit_freq, 0, sizeof p->lit_freq), memset(p->dist_freq, 0, sizeof p->dist_freq);
}
static inline void emit_byte(packer *p, uint8_t b) {
    p->dist[p->n] = 0, p->what[p->n++] = b, p->lit_freq[b]++, p->covered++;
    if (p->n == BLOCK) write_block(p, false);
}
static inline void emit_copy(packer *p, int len, int dist) {
    p->dist[p->n] = (uint16_t)dist, p->what[p->n++] = (uint8_t)(len - 3);
    p->lit_freq[257 + p->len_code[len - 3]]++, p->dist_freq[dist_code_of(p, (uint32_t)dist - 1)]++, p->covered += (size_t)len;
    if (p->n == BLOCK) write_block(p, false);
}
static inline uint32_t hash3(const uint8_t *s) {
    uint32_t v;
    memcpy(&v, s, 4); /* four are read, three are used: callers keep four in reach */
    return ((v & 0xffffff) * 0x9E3779B1u) >> (32 - HASH_BITS);
}
/* Notes that these three bytes are at `at`, and gives the place they were seen before (-1: never). */
static inline int32_t note(packer *p, size_t at) {
    uint32_t h = hash3(p->in + at);
    int32_t before = p->head[h];
    p->prev[(at - p->base) & (WINDOW - 1)] = before, p->head[h] = (int32_t)(at - p->base);
    return before;
}
static inline int same_bytes(const uint8_t *a, const uint8_t *b, int max) {
    int n = 0;
    while (n + 8 <= max) {
        uint64_t x, y;
        memcpy(&x, a + n, 8), memcpy(&y, b + n, 8);
        if (x != y) return n + (__builtin_ctzll(x ^ y) >> 3);
        n += 8;
    }
    while (n < max && a[n] == b[n]) n++;
    return n;
}
/* The longest copy for the bytes at `at` that is longer than `best`, starting the search at `cand`. */
static int longest(const packer *p, size_t at, int32_t cand, int best, int *dist) {
    size_t left = p->len - at;
    int max = left > MAX_MATCH ? MAX_MATCH : (int)left, tries = best >= p->e.good && p->e.good ? p->e.chain >> 2 : p->e.chain;
    int nice = p->e.nice < max ? p->e.nice : max;
    const uint8_t *s = p->in + at;
    if (best >= max) return best;
    size_t here = at - p->base; /* counted like the places in the tables */
    while (cand >= 0 && here - (size_t)cand <= WINDOW && tries-- > 0) {
        const uint8_t *m = p->in + p->base + cand;
        if (m[best] == s[best] && m[0] == s[0]) {
            int n = same_bytes(m, s, max);
            if (n > best) {
                best = n, *dist = (int)(here - (size_t)cand);
                if (n >= nice) break;
            }
        }
        int32_t next = p->prev[(size_t)cand & (WINDOW - 1)];
        if (next >= cand) break; /* that place has been written over by a later one */
        cand = next;
    }
    return best;
}
/* One stretch of the data, which is packed a gigabyte at a time, each with tables of its own (see base). */
static void pack_stretch(packer *p, size_t end) {
    size_t at = p->covered, safe = end >= 3 ? end - 3 : 0; /* the last place hash3 may read from */
    if (!p->e.lazy) { /* quick: the first copy found is taken */
        while (at < end && !p->o.full) {
            int dist = 0, len = at < safe ? longest(p, at, note(p, at), MIN_MATCH - 1, &dist) : 0;
            if (len == MIN_MATCH && dist > TOO_FAR) len = 0;
            if (len < MIN_MATCH) {
                emit_byte(p, p->in[at++]);
                continue;
            }
            emit_copy(p, len, dist);
            if (len <= 16) /* what the copy covers is noted too, unless it is long: then looking it up later rarely pays */
                for (size_t k = at + 1; k < at + (size_t)len && k < safe; k++) note(p, k);
            at += (size_t)len;
        }
        return;
    }
    int len = MIN_MATCH - 1, dist = 0;
    bool held = false; /* the byte before `at` waits to hear whether a longer copy starts here */
    while (at < end && !p->o.full) {
        int before_len = len, before_dist = dist;
        int32_t cand = at < safe ? note(p, at) : -1;
        len = MIN_MATCH - 1;
        if (cand >= 0 && before_len < p->e.lazy) {
            len = longest(p, at, cand, MIN_MATCH - 1, &dist);
            if (len == MIN_MATCH && dist > TOO_FAR) len = MIN_MATCH - 1; /* three bytes from far away cost more than they save */
        }
        if (before_len >= MIN_MATCH && len <= before_len) { /* the copy from the byte before stands */
            emit_copy(p, before_len, before_dist);
            for (size_t k = at + 1, to = at - 1 + (size_t)before_len; k < to; k++)
                if (k < safe) note(p, k);
            at += (size_t)before_len - 1, held = false, len = MIN_MATCH - 1;
        } else {
            if (held) emit_byte(p, p->in[at - 1]);
            held = true, at++;
        }
    }
    if (held) emit_byte(p, p->in[at - 1]);
}
static void pack_run(packer *p) {
    if (p->e.chain) /* CK_PACK_NONE has none */
        for (size_t at = 0; at < p->len && !p->o.full;) {
            size_t end = p->len - at > (1u << 30) ? at + (1u << 30) : p->len;
            if (at) memset(p->head, 0xff, sizeof p->head);
            p->base = p->covered;
            pack_stretch(p, end);
            at = p->covered > end ? p->covered : end; /* the last copy may reach past the end of the stretch */
        }
    else p->covered = p->len;
    write_block(p, true);
    if (need(&p->o, 16)) to_byte(&p->o);
}
static void *no_room(size_t len) {
    ck_fail("Can't pack %zu bytes: there is not enough memory", len);
    return NULL;
}
static void *packed(const void *src, size_t len, ck_pack_level level, size_t *out_len, int wrap) {
    *out_len = 0;
    packer *p = malloc(sizeof *p);
    if (!p) return no_room(len);
    pack_begin(p, src, len, level);
    if (p->store) p->e = (effort){0};
    outbits *o = &p->o;
    if (!need(o, 32)) return free(p), no_room(len);
    if (wrap == 1) o->p[o->n++] = 0x78, o->p[o->n++] = level == CK_PACK_FAST ? 0x01 : level == CK_PACK_SMALL ? 0xDA : 0x9C;
    if (wrap == 2) { /* no time and no name in it: the same bytes for the same data */
        static const uint8_t head[10] = {0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 255};
        memcpy(o->p, head, 10), o->n = 10;
        o->p[8] = level == CK_PACK_SMALL ? 2 : level == CK_PACK_FAST ? 4 : 0;
    }
    pack_run(p);
    if (!need(o, 16)) return free(o->p), free(p), no_room(len);
    if (wrap == 1) {
        uint32_t a = ck_adler32(1, src, len);
        o->p[o->n++] = (uint8_t)(a >> 24), o->p[o->n++] = (uint8_t)(a >> 16), o->p[o->n++] = (uint8_t)(a >> 8), o->p[o->n++] = (uint8_t)a;
    }
    if (wrap == 2) {
        uint32_t c = ck_crc32(0, src, len), n = (uint32_t)len;
        memcpy(o->p + o->n, &c, 4), memcpy(o->p + o->n + 4, &n, 4), o->n += 8;
    }
    void *out = o->p;
    *out_len = o->n;
    free(p);
    return out;
}
void *ck_pack_raw(const void *src, size_t len, ck_pack_level level, size_t *out_len) { return packed(src, len, level, out_len, 0); }
void *ck_pack_zlib(const void *src, size_t len, ck_pack_level level, size_t *out_len) { return packed(src, len, level, out_len, 1); }
void *ck_pack_gzip(const void *src, size_t len, ck_pack_level level, size_t *out_len) { return packed(src, len, level, out_len, 2); }

/* Writes path.tmp and gives it the name: the file is there whole or not at all. */
static bool write_whole(const char *path, const void *data, size_t len) {
    char *tmp = ck_format("%s.tmp", path);
    bool ok = ck_write_file(tmp, data, len) && ck_move(tmp, path, true);
    if (!ok) {
        char *why = ck_strdup(ck_error());
        ck_remove(tmp);
        ck_fail("%s", why);
        free(why);
    }
    free(tmp);
    return ok;
}
bool ck_pack_file(const char *from, const char *to, ck_pack_level level) {
    size_t len, n;
    char *data = ck_read_file(from, &len);
    if (!data) return false;
    void *gz = ck_pack_gzip(data, len, level, &n);
    bool ok = gz && write_whole(to, gz, n);
    free(gz), free(data);
    return ok;
}

/* ================================ writing a zip ================================ */
struct ck_zip_new {
    char *path, *tmp, *why; /* why: the first thing that went wrong */
    FILE *f;
    uint64_t at; /* bytes written */
    ck_text dir; /* the list of what is inside, written at the end */
    uint64_t count;
    ck_map names;
    ck_pack_level level;
};
static bool zip_failed(ck_zip_new *z) { /* keeps ck_error() as the reason, once */
    if (!z->why) z->why = ck_strdup(ck_error());
    return false;
}
static void add16(ck_text *t, uint32_t v) { ck_addn(t, (const char[]){(char)v, (char)(v >> 8)}, 2); }
static void add32(ck_text *t, uint32_t v) { add16(t, v), add16(t, v >> 16); }
static void add64(ck_text *t, uint64_t v) { add32(t, (uint32_t)v), add32(t, (uint32_t)(v >> 32)); }
static bool zip_write(ck_zip_new *z, const void *data, size_t len) {
    if (len && fwrite(data, 1, len, z->f) != len) return ck_fail("Can't write %s: the disk is full or gone", z->path), zip_failed(z);
    z->at += len;
    return true;
}
ck_zip_new *ck_zip_begin(const char *path) {
    ck_zip_new *z = ck_calloc(1, sizeof *z);
    z->path = ck_strdup(path), z->tmp = ck_format("%s.tmp", path);
    z->f = ck_fopen(z->tmp, "wb");
    if (!z->f) zip_failed(z);
    else setvbuf(z->f, NULL, _IOFBF, 1 << 16);
    ck_reserve(&z->dir, 0);
    return z;
}
void ck_zip_level(ck_zip_new *z, ck_pack_level level) { z->level = level; }
size_t ck_zip_added(const ck_zip_new *z) { return (size_t)z->count; }
static void zip_free(ck_zip_new *z) {
    if (z->f) fclose(z->f);
    ck_text_free(&z->dir), ck_map_free(&z->names);
    free(z->path), free(z->tmp), free(z->why), free(z);
}
void ck_zip_cancel(ck_zip_new *z) {
    if (!z) return;
    if (z->f) fclose(z->f), z->f = NULL;
    ck_remove(z->tmp);
    zip_free(z);
}
/* One entry: its header and bytes into the file, its line into the list. data is as it goes in (packed or not). */
static bool zip_entry(ck_zip_new *z, const char *name, const void *data, uint64_t packed_len, uint64_t len, uint32_t crc, bool deflated, int64_t changed,
                      bool folder) {
    if (z->why) return false;
    char *clean = ck_replace(name, "\\", "/");
    size_t n = strlen(clean);
    while (n && clean[n - 1] == '/') clean[--n] = 0;
    bool ok = n && n < 65000 && safe_name(clean);
    if (!ok) ck_fail("Can't add \"%s\" to %s: a name inside a zip must stay inside the folder it is unpacked to", name, z->path);
    if (ok) {
        char *key = ck_lower(clean);
        ok = !ck_map_find(&z->names, key);
        if (ok) ck_map_set(&z->names, key, 1);
        else ck_fail("Can't add \"%s\" to %s: that name is in it already", name, z->path);
        free(key);
    }
    if (!ok) return free(clean), zip_failed(z);
    ck_text full = {0}, head = {0};
    ck_add(&full, clean);
    if (folder) ck_addc(&full, '/');
    free(clean);

    if (!changed) changed = ck_now();
    ck_when w = ck_local(changed); /* the old place for the time has room for 1980 to 2107, on the packing PC's clock */
    if (w.year < 1980) w = (ck_when){1980, 1, 1, 0, 0, 0};
    if (w.year > 2107) w = (ck_when){2107, 12, 31, 23, 59, 58};
    uint32_t dos_date = (uint32_t)(w.year - 1980) << 9 | (uint32_t)w.month << 5 | (uint32_t)w.day, dos_clock = (uint32_t)w.hour << 11 | (uint32_t)w.minute << 5 | (uint32_t)w.second / 2;
    bool big = len >= 0xffffffffu || packed_len >= 0xffffffffu, distant = z->at >= 0xffffffffu;
    bool stamp = changed >= 0 && changed <= INT32_MAX; /* the exact time, in UTC, where it fits */
    uint64_t here = z->at;

    add32(&head, 0x04034b50), add16(&head, big ? 45 : 20), add16(&head, 0x800), add16(&head, deflated ? 8 : 0);
    add16(&head, dos_clock), add16(&head, dos_date), add32(&head, crc);
    add32(&head, big ? 0xffffffffu : (uint32_t)packed_len), add32(&head, big ? 0xffffffffu : (uint32_t)len);
    add16(&head, (uint32_t)full.len), add16(&head, (big ? 20u : 0u) + (stamp ? 9u : 0u));
    ck_addn(&head, full.p, full.len);
    if (big) add16(&head, 1), add16(&head, 16), add64(&head, len), add64(&head, packed_len);
    if (stamp) add16(&head, 0x5455), add16(&head, 5), ck_addc(&head, 1), add32(&head, (uint32_t)changed);
    ok = zip_write(z, head.p, head.len) && zip_write(z, data, (size_t)packed_len);

    ck_text *d = &z->dir;
    add32(d, 0x02014b50), add16(d, 45), add16(d, big || distant ? 45 : 20), add16(d, 0x800), add16(d, deflated ? 8 : 0);
    add16(d, dos_clock), add16(d, dos_date), add32(d, crc);
    add32(d, big ? 0xffffffffu : (uint32_t)packed_len), add32(d, big ? 0xffffffffu : (uint32_t)len);
    add16(d, (uint32_t)full.len), add16(d, (big || distant ? 4u + (big ? 16u : 0u) + (distant ? 8u : 0u) : 0u) + (stamp ? 9u : 0u));
    add16(d, 0), add16(d, 0), add16(d, 0), add32(d, folder ? 0x10 : 0x20), add32(d, distant ? 0xffffffffu : (uint32_t)here);
    ck_addn(d, full.p, full.len);
    if (big || distant) {
        add16(d, 1), add16(d, (big ? 16u : 0u) + (distant ? 8u : 0u));
        if (big) add64(d, len), add64(d, packed_len);
        if (distant) add64(d, here);
    }
    if (stamp) add16(d, 0x5455), add16(d, 5), ck_addc(d, 1), add32(d, (uint32_t)changed);
    z->count++;
    ck_text_free(&full), ck_text_free(&head);
    return ok;
}
bool ck_zip_add(ck_zip_new *z, const char *name, const void *data, size_t len, int64_t changed) {
    if (z->why) return false;
    uint32_t crc = ck_crc32(0, data, len);
    size_t n = 0;
    void *small = z->level != CK_PACK_NONE && len > 16 ? ck_pack_raw(data, len, z->level, &n) : NULL;
    bool use = small && n < len; /* packed or, if that is no smaller or there was no memory for it, as it is */
    bool ok = zip_entry(z, name, use ? small : data, use ? n : len, len, crc, use, changed, false);
    free(small);
    return ok;
}
/* Windows counts in steps of 100 ns since 1601; ck_now in seconds since 1970. */
static int64_t from_file_time(int64_t t) { return t / 10000000 - 11644473600ll; }
bool ck_zip_add_file(ck_zip_new *z, const char *name, const char *path) {
    if (z->why) return false;
    size_t len;
    int64_t t = ck_file_time(path);
    char *data = ck_read_file(path, &len);
    if (!data) return zip_failed(z);
    bool ok = ck_zip_add(z, name, data, len, t > 0 ? from_file_time(t) : 0);
    free(data);
    return ok;
}
bool ck_zip_add_folder(ck_zip_new *z, const char *name, const char *folder) {
    if (z->why) return false;
    ck_files files = {0};
    if (!ck_list_folder(&files, folder)) return zip_failed(z);
    bool ok = true;
    for (size_t i = 0; ok && i < files.n; i++) {
        const ck_file *f = &files.v[i];
        if (f->is_link) continue;
        char *inside = name && *name ? ck_format("%s/%s", name, f->name) : ck_strdup(f->name);
        if (f->is_dir) ok = zip_entry(z, inside, NULL, 0, 0, 0, false, from_file_time(f->modified), true) && ck_zip_add_folder(z, inside, f->path);
        else ok = ck_zip_add_file(z, inside, f->path);
        free(inside);
    }
    ck_files_free(&files);
    return ok;
}
bool ck_zip_end(ck_zip_new *z) {
    if (!z->why) {
        uint64_t start = z->at, size = z->dir.len;
        ck_text end = {0};
        if (z->count >= 0xffff || start >= 0xffffffffu || size >= 0xffffffffu) { /* the large form first, and where it is */
            add32(&end, 0x06064b50), add64(&end, 44), add16(&end, 45), add16(&end, 45), add32(&end, 0), add32(&end, 0);
            add64(&end, z->count), add64(&end, z->count), add64(&end, size), add64(&end, start);
            add32(&end, 0x07064b50), add32(&end, 0), add64(&end, start + size), add32(&end, 1);
        }
        uint32_t count = z->count >= 0xffff ? 0xffff : (uint32_t)z->count;
        add32(&end, 0x06054b50), add16(&end, 0), add16(&end, 0), add16(&end, count), add16(&end, count);
        add32(&end, size >= 0xffffffffu ? 0xffffffffu : (uint32_t)size), add32(&end, start >= 0xffffffffu ? 0xffffffffu : (uint32_t)start), add16(&end, 0);
        bool ok = zip_write(z, z->dir.p, z->dir.len) && zip_write(z, end.p, end.len);
        ck_text_free(&end);
        if (ok && fflush(z->f)) ck_fail("Can't write %s: the disk is full or gone", z->path), zip_failed(z);
        if (fclose(z->f) && !z->why) ck_fail("Can't write %s: the disk is full or gone", z->path), zip_failed(z);
        z->f = NULL;
        if (!z->why && !ck_move(z->tmp, z->path, true)) zip_failed(z);
    }
    bool ok = !z->why;
    char *why = z->why ? ck_strdup(z->why) : NULL;
    if (!ok) {
        if (z->f) fclose(z->f), z->f = NULL;
        ck_remove(z->tmp);
    }
    zip_free(z);
    if (!ok) ck_fail("%s", why);
    free(why);
    return ok;
}
bool ck_zip_folder(const char *folder, const char *zip_path, ck_pack_level level) {
    ck_zip_new *z = ck_zip_begin(zip_path);
    ck_zip_level(z, level);
    ck_zip_add_folder(z, "", folder);
    return ck_zip_end(z);
}
