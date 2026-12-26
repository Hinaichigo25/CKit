/* cksearch.c - see cksearch.h. */
#include "cksearch.h"

#include <stdlib.h>
#include <string.h>

#include "cksearch_tables.h"

/* ---- making text ready ---- */

enum { SEPARATOR = 0xFFFFFFFFu, DROPPED = 0xFFFFFFFEu };

/* What a character outside ASCII becomes: itself, another, SEPARATOR, DROPPED, or (returning the count in *more) several
   that start at *several. */
static uint32_t folded(uint32_t cp, const uint32_t **several, int *more) {
    *more = 0;
    size_t lo = 0, hi = sizeof gone_ranges / sizeof *gone_ranges;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (cp > gone_ranges[mid][1]) lo = mid + 1;
        else if (cp < gone_ranges[mid][0]) hi = mid;
        else return gone_ranges[mid][2] ? DROPPED : SEPARATOR;
    }
    lo = 0, hi = sizeof fold_from / sizeof *fold_from;
    while (lo < hi) {
        size_t mid = (lo + hi) / 2;
        if (fold_from[mid] < cp) lo = mid + 1;
        else hi = mid;
    }
    if (lo == sizeof fold_from / sizeof *fold_from || fold_from[lo] != cp) return cp;
    uint32_t to = fold_to[lo];
    if (!(to & 0x80000000u)) return to;
    const uint32_t *p = fold_pool + (to & 0x7FFFFFFFu);
    *more = (int)p[0], *several = p + 1;
    return p[1];
}
void ck_search_key_add(ck_text *out, const char *text) {
    bool gap = false; /* a separator is owed, if a word follows */
    size_t start = out->len;
    ck_reserve(out, out->len + strlen(text));
    for (const char *s = text; *s;) {
        unsigned char c = (unsigned char)*s;
        if (c < 0x80) { /* nearly everything, so it goes without the tables */
            s++;
            if (c == '\'') continue;
            if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + 32);
            if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) {
                if (gap && out->len > start) ck_addc(out, ' ');
                gap = false;
                ck_addc(out, (char)c);
            } else gap = true;
            continue;
        }
        const uint32_t *several = NULL;
        int more;
        uint32_t cp = ck_utf8_next(&s), to = folded(cp, &several, &more);
        if (to == DROPPED || cp == 0x2019 || cp == 0x2BC) continue; /* accents, and the curved apostrophes */
        if (to == SEPARATOR) { gap = true; continue; }
        if (gap && out->len > start) ck_addc(out, ' ');
        gap = false;
        if (!more) ck_add_cp(out, to);
        for (int i = 0; i < more; i++) ck_add_cp(out, several[i]);
    }
    ck_reserve(out, out->len); /* "" rather than nothing */
}
char *ck_search_key(const char *text) {
    ck_text t = {0};
    ck_search_key_add(&t, text);
    return ck_take(&t);
}

/* ---- slips ---- */

enum { LONGEST = 64 }; /* characters of a word that count; no word people type is longer */

static int decode(const char *s, size_t bytes, uint32_t *out) { /* up to LONGEST characters */
    int n = 0;
    for (const char *end = s + bytes; s < end && n < LONGEST;) {
        if ((unsigned char)*s < 0x80) out[n++] = (unsigned char)*s++;
        else out[n++] = ck_utf8_next(&s);
    }
    return n;
}
/* Slips that turn a into b; most + 1 if more than most. *begun, if asked for: the same for the beginning of b that fits
   best. A row for each character of a, but only the 2 * most + 1 places near the diagonal: the rest could not end
   within most anyway. */
static int slips(const uint32_t *a, int na, const uint32_t *b, int nb, int most, int *begun) {
    if (begun) *begun = most + 1;
    if (na - nb > most || (!begun && nb - na > most)) return most + 1;
    bool whole = nb - na <= most;
    if (!whole) nb = na + most; /* more of b can't matter to a beginning */
    enum { FAR = 1 << 20 };
    int rows[3][LONGEST + 1], *before = rows[0], *last = rows[1], *now = rows[2];
    for (int j = 0; j <= nb; j++) before[j] = FAR, last[j] = j <= most ? j : FAR;
    for (int i = 1; i <= na; i++) {
        int from = i - most > 1 ? i - most : 1, to = i + most < nb ? i + most : nb, least = FAR;
        now[from - 1] = from == 1 ? (i <= most ? i : FAR) : FAR;
        if (from == 1) least = now[0];
        for (int j = from; j <= to; j++) {
            int v = last[j - 1] + (a[i - 1] != b[j - 1]);        /* the same, or one wrong */
            if (last[j] + 1 < v) v = last[j] + 1;                /* one too many */
            if (now[j - 1] + 1 < v) v = now[j - 1] + 1;          /* one missing */
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1] && before[j - 2] + 1 < v) v = before[j - 2] + 1; /* two swapped */
            now[j] = v;
            if (v < least) least = v;
        }
        if (to < nb) now[to + 1] = FAR;
        if (least > most) return most + 1;
        int *t = before;
        before = last, last = now, now = t;
    }
    if (begun)
        for (int j = na - most > 0 ? na - most : 0; j <= nb; j++)
            if (last[j] < *begun) *begun = last[j];
    return whole && last[nb] <= most ? last[nb] : most + 1;
}
int ck_slips(const char *a, const char *b, int most) {
    uint32_t ua[LONGEST], ub[LONGEST];
    if (most < 0) most = 0;
    if (most > LONGEST) most = LONGEST;
    int na = decode(a, strlen(a), ua), nb = decode(b, strlen(b), ub);
    return slips(ua, na, ub, nb, most, NULL);
}

/* ---- the texts ---- */

typedef struct {
    uint32_t at;   /* in the key */
    uint16_t len;  /* bytes */
    uint16_t n;    /* characters */
    uint64_t has;  /* which characters are in it, see sign() */
} word;
typedef struct {
    uint32_t key, len;    /* its key: where in keys, and how long */
    uint32_t word, words; /* its words: the first, and how many */
    uint64_t has;         /* the characters of all of them */
} item;
struct ck_search {
    ck_text keys; /* every key, each with a 0 behind it */
    word *w;
    size_t nw, capw;
    item *v;
    size_t n, cap;
};

/* One bit for each character there is in a word, so that two words can be told apart at a glance: a word with three
   letters the other lacks is more than two slips away, whatever the order. Letters and digits have a bit each, the
   rest share. */
static inline uint64_t sign(uint32_t cp) {
    if (cp >= 'a' && cp <= 'z') return (uint64_t)1 << (cp - 'a');
    if (cp >= '0' && cp <= '9') return (uint64_t)1 << (26 + cp - '0');
    return (uint64_t)1 << (36 + cp % 28);
}
static void add_words(ck_search *s, const char *key, uint32_t base) {
    for (const char *p = key; *p;) {
        const char *start = p;
        word w = {.at = base + (uint32_t)(p - key)};
        while (*p && *p != ' ') {
            uint32_t cp = (unsigned char)*p < 0x80 ? (unsigned char)*p++ : ck_utf8_next(&p);
            w.has |= sign(cp);
            if (w.n < UINT16_MAX) w.n++;
        }
        w.len = p - start > UINT16_MAX ? UINT16_MAX : (uint16_t)(p - start);
        CK_PUSH(s->w, s->nw, s->capw, w);
        while (*p == ' ') p++;
    }
}
ck_search *ck_search_open(void) { return ck_calloc(1, sizeof(ck_search)); }
void ck_search_close(ck_search *s) {
    if (!s) return;
    ck_text_free(&s->keys);
    free(s->w), free(s->v), free(s);
}
void ck_search_clear(ck_search *s) {
    ck_text_clear(&s->keys);
    s->nw = s->n = 0;
}
size_t ck_search_count(const ck_search *s) { return s->n; }
size_t ck_search_add(ck_search *s, const char *text) {
    item it = {.key = (uint32_t)s->keys.len, .word = (uint32_t)s->nw};
    ck_search_key_add(&s->keys, text);
    it.len = (uint32_t)s->keys.len - it.key;
    ck_addc(&s->keys, '\0');
    add_words(s, s->keys.p + it.key, it.key);
    it.words = (uint32_t)s->nw - it.word;
    for (uint32_t i = 0; i < it.words; i++) it.has |= s->w[it.word + i].has;
    CK_PUSH(s->v, s->n, s->cap, it);
    return s->n - 1;
}

/* ---- what was typed ---- */

enum { MOST_WORDS = 16 };
typedef struct {
    const char *p; /* in the typed key */
    size_t len;
    uint32_t cp[LONGEST];
    int n, most;   /* characters, and how many slips it may have */
    uint64_t has;
} asked;
typedef struct {
    char *key;
    asked w[MOST_WORDS];
    int n;
} query;

static void read_query(query *q, const char *typed) {
    q->key = ck_search_key(typed), q->n = 0;
    for (const char *p = q->key; *p && q->n < MOST_WORDS;) {
        asked *a = &q->w[q->n++];
        a->p = p, a->len = strcspn(p, " "), a->has = 0;
        a->n = decode(p, a->len, a->cp);
        for (int i = 0; i < a->n; i++) a->has |= sign(a->cp[i]);
        a->most = a->n <= 3 ? 0 : a->n <= 7 ? 1 : 2;
        p += a->len;
        while (*p == ' ') p++;
    }
}
/* The first place where what (n bytes) is in s (len bytes), or NULL. */
static const char *find_bytes(const char *s, size_t len, const char *what, size_t n) {
    if (n > len) return NULL;
    for (const char *p = s, *end = s + len - n; p <= end; p++) {
        p = memchr(p, what[0], (size_t)(end - p) + 1);
        if (!p) return NULL;
        if (!memcmp(p, what, n)) return p;
    }
    return NULL;
}
static inline int count_bits(uint64_t v) { return __builtin_popcountll(v); }

/* How well one typed word is found in one text; 0 if not. *first: it was found in the text's first word. */
static int word_score(const ck_search *s, const item *it, const asked *a, bool *first) {
    const char *key = s->keys.p + it->key;
    const word *w = s->w + it->word;
    int best = 0, lacks = count_bits(a->has & ~it->has);
    *first = false;
    if (lacks > a->most) return 0; /* the text does not even have the letters: most texts leave here */
    /* As it was typed? Looking through the whole key at once settles that. */
    for (const char *hit = lacks ? NULL : find_bytes(key, it->len, a->p, a->len); hit; hit = find_bytes(hit + 1, it->len - (size_t)(hit + 1 - key), a->p, a->len)) {
        bool starts = hit == key || hit[-1] == ' ', ends = hit[a->len] == ' ' || hit[a->len] == '\0';
        int v = starts && ends ? 100 : starts ? 80 : 60; /* a whole word, a begun one, a part of one */
        if (v > best) best = v, *first = starts && hit == key;
        if (best == 100) return best;
    }
    if (best || !a->most) return best;
    for (uint32_t i = 0; i < it->words; i++) {
        /* too short to be it, or too many letters it does not have */
        if ((int)w[i].n < a->n - a->most || count_bits(a->has & ~w[i].has) > a->most) continue;
        uint32_t cp[LONGEST];
        int n = decode(s->keys.p + w[i].at, w[i].len, cp);
        int begun, whole = slips(a->cp, a->n, cp, n, a->most, &begun), v = 0;
        if (whole <= a->most) v = 50 - 10 * whole;
        else if (begun <= a->most) v = 35 - 10 * begun;
        if (v > best) best = v, *first = i == 0;
    }
    return best;
}
static int item_score(const ck_search *s, const item *it, const query *q) {
    int sum = 0;
    bool first;
    for (int i = 0; i < q->n; i++) {
        int v = word_score(s, it, &q->w[i], &first);
        if (!v) return 0;
        sum += v * 10 + (i == 0 && first ? 30 : 0); /* it begins the way the typing began */
    }
    /* of two that fit as well, the shorter one is nearer to what was meant */
    int longer = (int)(it->len / 8);
    return sum + 99 - (longer > 99 ? 99 : longer);
}
/* Whether a is the better hit: the higher score, and of equal ones the one added first. */
static inline bool better(ck_search_hit a, ck_search_hit b) { return a.score != b.score ? a.score > b.score : a.at < b.at; }
/* h[0..n) is a heap with its worst hit on top; this lets the hit at i sink to where it belongs. */
static void sink(ck_search_hit *h, size_t n, size_t i) {
    for (;;) {
        size_t worst = i, l = 2 * i + 1, r = l + 1;
        if (l < n && better(h[worst], h[l])) worst = l;
        if (r < n && better(h[worst], h[r])) worst = r;
        if (worst == i) return;
        ck_search_hit t = h[i];
        h[i] = h[worst], h[worst] = t;
        i = worst;
    }
}
size_t ck_search_find(const ck_search *s, const char *typed, ck_search_hit *out, size_t max) {
    query q;
    read_query(&q, typed);
    size_t n = 0;
    /* Only the best max are wanted, so only those are kept, with the worst of them at hand to compare against: a short
       word that fits half of all texts costs no more than one that fits ten. */
    for (size_t i = 0; q.n && max && i < s->n; i++) {
        ck_search_hit h = {i, item_score(s, &s->v[i], &q)};
        if (!h.score) continue;
        if (n < max) {
            out[n++] = h;
            if (n == max)
                for (size_t k = n / 2; k-- > 0;) sink(out, n, k);
        } else if (better(h, out[0])) out[0] = h, sink(out, n, 0);
    }
    if (n < max)
        for (size_t k = n / 2; k-- > 0;) sink(out, n, k);
    for (size_t left = n; left > 1;) { /* the worst goes to the end, again and again: best first */
        ck_search_hit t = out[0];
        out[0] = out[--left], out[left] = t;
        sink(out, left, 0);
    }
    free(q.key);
    return n;
}
int ck_search_score(const char *text, const char *typed) {
    ck_search s = {0};
    ck_search_add(&s, text);
    query q;
    read_query(&q, typed);
    int score = q.n ? item_score(&s, &s.v[0], &q) : 0;
    free(q.key), ck_text_free(&s.keys);
    free(s.w), free(s.v);
    return score;
}
