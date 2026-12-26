#include "ckmap.h"

#include <stdlib.h>
#include <string.h>

struct ck_map_entry {
    char *key;
    int64_t value;
    uint32_t len, hash;
};
typedef struct ck_map_entry entry;

#define GONE 0xFFFFFFFFu /* the place in a slot whose key was removed */

__extension__ typedef unsigned __int128 u128;

static uint64_t mix(uint64_t a, uint64_t b) {
    u128 p = (u128)a * b;
    return (uint64_t)p ^ (uint64_t)(p >> 64);
}

static uint32_t hash(const char *s, size_t n) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ n, w;
    for (; n >= 8; s += 8, n -= 8) {
        memcpy(&w, s, 8);
        h = mix(h ^ w, 0xD6E8FEB86659FD93ull);
    }
    w = 0;
    memcpy(&w, s, n);
    h = mix(h ^ w, 0xA0761D6478BD642Full);
    return (uint32_t)(h ^ h >> 32);
}

/* The slot that holds key, or slots if none does. */
static size_t find(const ck_map *m, const char *key, size_t len, uint32_t h) {
    if (!m->slots) return 0;
    size_t mask = m->slots - 1;
    for (size_t s = h & mask; m->slot[s]; s = (s + 1) & mask) {
        uint32_t place = (uint32_t)m->slot[s];
        if (m->slot[s] >> 32 != h || place == GONE) continue;
        const entry *e = &m->e[place - 1];
        if (e->len == len && memcmp(e->key, key, len) == 0) return s;
    }
    return m->slots;
}

static char *keep(ck_arena *a, const char *key, size_t len) {
    char *p = ck_arena_alloc(a, len + 1);
    memcpy(p, key, len), p[len] = 0;
    return p;
}

/* Room for one more: drops what was removed, and doubles if that is not enough. */
static void rebuild(ck_map *m) {
    size_t cap = m->cap ? m->cap : 8;
    while (m->n + 1 > cap / 4 * 3) cap *= 2; /* at least a quarter free, so this stays rare */
    if (cap >= GONE / 2) {
        fputs("ck_map: too many keys\n", stderr);
        abort();
    }
    bool gone = m->used != m->n;
    entry *e = ck_alloc(cap * sizeof *e);
    ck_arena keys = {0};
    size_t n = 0;
    for (size_t i = 0; i < m->used; i++) {
        if (!m->e[i].key) continue;
        e[n] = m->e[i];
        if (gone) e[n].key = keep(&keys, e[n].key, e[n].len); /* so removed keys give their memory back */
        n++;
    }
    if (gone) {
        ck_arena_free(&m->keys);
        m->keys = keys;
    }
    free(m->e);
    free(m->slot);
    m->e = e;
    m->cap = cap;
    m->used = n;
    m->slots = cap * 2; /* at most half full */
    m->slot = ck_calloc(m->slots, sizeof *m->slot);
    for (size_t i = 0; i < n; i++) {
        size_t s = e[i].hash & (m->slots - 1);
        while (m->slot[s]) s = (s + 1) & (m->slots - 1);
        m->slot[s] = (uint64_t)e[i].hash << 32 | (i + 1);
    }
}

int64_t *ck_map_find(const ck_map *m, const char *key) { return ck_map_find_n(m, key, strlen(key)); }
int64_t *ck_map_find_n(const ck_map *m, const char *key, size_t len) {
    size_t s = find(m, key, len, hash(key, len));
    return s < m->slots ? &m->e[(uint32_t)m->slot[s] - 1].value : NULL;
}

bool ck_map_get(const ck_map *m, const char *key, int64_t *value) {
    const int64_t *v = ck_map_find(m, key);
    if (v) *value = *v;
    return v != NULL;
}

int64_t *ck_map_add(ck_map *m, const char *key) { return ck_map_add_n(m, key, strlen(key)); }
int64_t *ck_map_add_n(ck_map *m, const char *key, size_t len) {
    uint32_t h = hash(key, len);
    size_t s = find(m, key, len, h);
    if (s < m->slots) return &m->e[(uint32_t)m->slot[s] - 1].value;
    char *copy = NULL;
    if (m->used == m->cap) {
        copy = ck_alloc(len + 1), memcpy(copy, key, len); /* key may be one of the map's own, which are about to move */
        rebuild(m);
    }
    entry *e = &m->e[m->used++];
    *e = (entry){keep(&m->keys, copy ? copy : key, len), 0, (uint32_t)len, h};
    free(copy);
    m->n++;
    s = h & (m->slots - 1);
    while (m->slot[s] && (uint32_t)m->slot[s] != GONE) s = (s + 1) & (m->slots - 1);
    m->slot[s] = (uint64_t)h << 32 | m->used;
    return &e->value;
}

void ck_map_set(ck_map *m, const char *key, int64_t value) { *ck_map_add(m, key) = value; }

bool ck_map_remove(ck_map *m, const char *key) {
    size_t len = strlen(key), s = find(m, key, len, hash(key, len));
    if (s >= m->slots) return false;
    m->e[(uint32_t)m->slot[s] - 1].key = NULL;
    m->slot[s] = GONE;
    m->n--;
    return true;
}

bool ck_map_next(const ck_map *m, size_t *at, const char **key, int64_t *value) {
    while (*at < m->used) {
        const entry *e = &m->e[(*at)++];
        if (!e->key) continue;
        if (key) *key = e->key;
        if (value) *value = e->value;
        return true;
    }
    return false;
}

void ck_map_clear(ck_map *m) {
    if (m->slots) memset(m->slot, 0, m->slots * sizeof *m->slot);
    m->n = m->used = 0;
    ck_arena_reset(&m->keys);
}

void ck_map_free(ck_map *m) {
    free(m->e);
    free(m->slot);
    ck_arena_free(&m->keys);
    *m = (ck_map){0};
}
