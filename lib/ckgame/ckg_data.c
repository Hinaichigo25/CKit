/* ckg_data.c - handle pool, weighted random, shuffle bag, 2D A* pathfinding and gradient noise. See ckg_data.h. */
#include "ckgame/ckg_data.h"

#include <stdlib.h>
#include <string.h>

static inline int32_t fast_floori(float x) {
    int32_t i = (int32_t)x;
    return i - (x < (float)i);
}

/* ================================ generational handle pool ================================ */

void ck_pool_init(ck_pool *p, size_t elem_size) {
    memset(p, 0, sizeof *p);
    p->elem_size = elem_size ? elem_size : 1;
}

void ck_pool_reserve(ck_pool *p, size_t cap) {
    if (!p->elem_size) ck_pool_init(p, 1);
    if (cap > p->dense_cap) {
        p->dense = ck_realloc(p->dense, cap * p->elem_size);
        p->dense_slot = ck_realloc(p->dense_slot, cap * sizeof *p->dense_slot);
        p->dense_cap = cap;
    }
    if (cap > p->slot_cap) {
        p->sparse_dense = ck_realloc(p->sparse_dense, cap * sizeof *p->sparse_dense);
        p->sparse_gen = ck_realloc(p->sparse_gen, cap * sizeof *p->sparse_gen);
        p->sparse_alive = ck_realloc(p->sparse_alive, cap * sizeof *p->sparse_alive);
        p->slot_cap = cap;
    }
}

void ck_pool_clear(ck_pool *p) {
    /* Bump every live slot's generation so all previously handed-out handles become stale. */
    for (size_t i = 0; i < p->count; i++) {
        uint32_t slot = p->dense_slot[i];
        p->sparse_alive[slot] = 0;
        p->sparse_gen[slot]++;
        if (p->sparse_gen[slot] == 0) p->sparse_gen[slot] = 1;
        p->sparse_dense[slot] = p->free_head;
        p->free_head = slot + 1;
    }
    p->count = 0;
}

void ck_pool_free(ck_pool *p) {
    free(p->dense);
    free(p->dense_slot);
    free(p->sparse_dense);
    free(p->sparse_gen);
    free(p->sparse_alive);
    memset(p, 0, sizeof *p);
}

ck_handle ck_pool_add(ck_pool *p, void **out_ptr) {
    if (!p->elem_size) ck_pool_init(p, 1);
    uint32_t slot;
    if (p->free_head != 0) {
        slot = p->free_head - 1;
        p->free_head = p->sparse_dense[slot];
    } else {
        if (p->slot_n == p->slot_cap) {
            size_t cap = p->slot_cap ? p->slot_cap * 2 : 32;
            p->sparse_dense = ck_realloc(p->sparse_dense, cap * sizeof *p->sparse_dense);
            p->sparse_gen = ck_realloc(p->sparse_gen, cap * sizeof *p->sparse_gen);
            p->sparse_alive = ck_realloc(p->sparse_alive, cap * sizeof *p->sparse_alive);
            p->slot_cap = cap;
        }
        slot = (uint32_t)p->slot_n++;
        p->sparse_gen[slot] = 1;
    }

    if (p->count == p->dense_cap) {
        size_t cap = p->dense_cap ? p->dense_cap * 2 : 32;
        p->dense = ck_realloc(p->dense, cap * p->elem_size);
        p->dense_slot = ck_realloc(p->dense_slot, cap * sizeof *p->dense_slot);
        p->dense_cap = cap;
    }
    uint32_t dense_i = (uint32_t)p->count++;
    void *item = p->dense + (size_t)dense_i * p->elem_size;
    memset(item, 0, p->elem_size);
    p->dense_slot[dense_i] = slot;
    p->sparse_dense[slot] = dense_i;
    p->sparse_alive[slot] = 1;
    if (out_ptr) *out_ptr = item;
    return (ck_handle){slot, p->sparse_gen[slot]};
}

bool ck_pool_alive(const ck_pool *p, ck_handle h) {
    return h.gen != 0 && h.idx < p->slot_n && p->sparse_alive[h.idx] && p->sparse_gen[h.idx] == h.gen;
}

void *ck_pool_get(const ck_pool *p, ck_handle h) {
    if (!ck_pool_alive(p, h)) return NULL;
    return p->dense + (size_t)p->sparse_dense[h.idx] * p->elem_size;
}

bool ck_pool_remove(ck_pool *p, ck_handle h) {
    if (!ck_pool_alive(p, h)) return false;
    uint32_t slot = h.idx;
    uint32_t dense_i = p->sparse_dense[slot];
    uint32_t last_i = (uint32_t)(p->count - 1);
    if (dense_i != last_i) {
        uint32_t moved_slot = p->dense_slot[last_i];
        memcpy(p->dense + (size_t)dense_i * p->elem_size, p->dense + (size_t)last_i * p->elem_size, p->elem_size);
        p->dense_slot[dense_i] = moved_slot;
        p->sparse_dense[moved_slot] = dense_i;
    }
    p->count--;
    p->sparse_alive[slot] = 0;
    p->sparse_gen[slot]++;
    if (p->sparse_gen[slot] == 0) p->sparse_gen[slot] = 1;
    p->sparse_dense[slot] = p->free_head;
    p->free_head = slot + 1;
    return true;
}

ck_handle ck_pool_handle_at(const ck_pool *p, size_t dense_index) {
    if (dense_index >= p->count) return CK_HANDLE_NONE;
    uint32_t slot = p->dense_slot[dense_index];
    return (ck_handle){slot, p->sparse_gen[slot]};
}

/* ================================ weighted random table ================================ */

void ck_weighted_reserve(ck_weighted *w, size_t cap) {
    if (cap > w->cap) {
        w->weights = ck_realloc(w->weights, cap * sizeof *w->weights);
        w->prefix = ck_realloc(w->prefix, cap * sizeof *w->prefix);
        w->cap = cap;
    }
}

void ck_weighted_clear(ck_weighted *w) {
    w->n = 0;
    w->total = 0.0f;
    w->dirty = false;
}

void ck_weighted_free(ck_weighted *w) {
    free(w->weights);
    free(w->prefix);
    memset(w, 0, sizeof *w);
}

size_t ck_weighted_add(ck_weighted *w, float weight) {
    if (weight < 0.0f) weight = 0.0f;
    if (w->n == w->cap) ck_weighted_reserve(w, w->cap ? w->cap * 2 : 16);
    size_t idx = w->n++;
    w->weights[idx] = weight;
    w->dirty = true;
    return idx;
}

void ck_weighted_set(ck_weighted *w, size_t index, float weight) {
    if (index >= w->n) return;
    w->weights[index] = weight < 0.0f ? 0.0f : weight;
    w->dirty = true;
}

size_t ck_weighted_pick(ck_weighted *w, ck_rand *rng) {
    if (!w->n) return SIZE_MAX;
    if (w->dirty) {
        double sum = 0.0;
        for (size_t i = 0; i < w->n; i++) {
            sum += (double)w->weights[i];
            w->prefix[i] = (float)sum;
        }
        w->total = (float)sum;
        w->dirty = false;
    }
    if (w->total <= 0.0f) return SIZE_MAX;
    float r = (float)(ck_rand_01(rng) * (double)w->total);
    size_t lo = 0, hi = w->n - 1;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (w->prefix[mid] <= r) lo = mid + 1;
        else hi = mid;
    }
    return lo;
}

/* ================================ shuffle bag ================================ */

void ck_bag_reserve(ck_bag *b, size_t cap) {
    if (cap > b->cap) {
        b->items = ck_realloc(b->items, cap * sizeof *b->items);
        b->cap = cap;
    }
}

void ck_bag_clear(ck_bag *b) {
    b->n = 0;
    b->pos = 0;
}

void ck_bag_free(ck_bag *b) {
    free(b->items);
    memset(b, 0, sizeof *b);
}

void ck_bag_add(ck_bag *b, uint32_t value, uint32_t copies) {
    if (!copies) return;
    if (b->n + copies > b->cap) {
        size_t cap = b->cap ? b->cap * 2 : 16;
        while (cap < b->n + copies) cap *= 2;
        ck_bag_reserve(b, cap);
    }
    for (uint32_t i = 0; i < copies; i++) b->items[b->n++] = value;
    b->pos = b->n; /* trigger fresh shuffle on next draw */
}

void ck_bag_fill_range(ck_bag *b, uint32_t count) {
    ck_bag_clear(b);
    ck_bag_reserve(b, count);
    for (uint32_t i = 0; i < count; i++) b->items[b->n++] = i;
    b->pos = b->n;
}

bool ck_bag_try_next(ck_bag *b, ck_rand *rng, uint32_t *out_value) {
    if (!b->n) return false;
    if (b->pos >= b->n) {
        ck_rand_shuffle(rng, b->items, b->n, sizeof *b->items);
        b->pos = 0;
    }
    uint32_t v = b->items[b->pos++];
    if (out_value) *out_value = v;
    return true;
}

uint32_t ck_bag_next(ck_bag *b, ck_rand *rng) {
    uint32_t v = 0;
    ck_bag_try_next(b, rng, &v);
    return v;
}

/* ================================ 2D grid A* pathfinding ================================ */

void ck_astar_reserve(ck_astar *a, size_t max_cells) {
    if (max_cells > a->grid_cap) {
        a->g_score = ck_realloc(a->g_score, max_cells * sizeof *a->g_score);
        a->parent = ck_realloc(a->parent, max_cells * sizeof *a->parent);
        a->stamp = ck_realloc(a->stamp, max_cells * sizeof *a->stamp);
        memset(a->stamp + a->grid_cap, 0, (max_cells - a->grid_cap) * sizeof *a->stamp);
        a->grid_cap = max_cells;
    }
}

void ck_astar_free(ck_astar *a) {
    free(a->g_score);
    free(a->parent);
    free(a->stamp);
    free(a->closed);
    free(a->heap_node);
    free(a->heap_f);
    memset(a, 0, sizeof *a);
}

static void astar_heap_push(ck_astar *a, int32_t node, float f) {
    if (a->heap_n == a->heap_cap) {
        size_t cap = a->heap_cap ? a->heap_cap * 2 : 64;
        a->heap_node = ck_realloc(a->heap_node, cap * sizeof *a->heap_node);
        a->heap_f = ck_realloc(a->heap_f, cap * sizeof *a->heap_f);
        a->heap_cap = cap;
    }
    int32_t *hn = a->heap_node;
    float *hf = a->heap_f;
    size_t i = a->heap_n++;
    while (i > 0) {
        size_t p = (i - 1) >> 2;
        if (hf[p] <= f) break;
        hn[i] = hn[p];
        hf[i] = hf[p];
        i = p;
    }
    hn[i] = node;
    hf[i] = f;
}

static int32_t astar_heap_pop(ck_astar *a) {
    int32_t *hn = a->heap_node;
    float *hf = a->heap_f;
    int32_t top = hn[0];
    size_t n = --a->heap_n;
    if (n > 0) {
        int32_t node = hn[n];
        float f = hf[n];
        size_t i = 0;
        for (;;) {
            size_t c = (i << 2) + 1;
            if (c >= n) break;
            size_t best = c;
            float best_f = hf[c];
            size_t end = c + 4 < n ? c + 4 : n;
            for (size_t k = c + 1; k < end; k++) {
                if (hf[k] < best_f) {
                    best = k;
                    best_f = hf[k];
                }
            }
            if (f <= best_f) break;
            hn[i] = hn[best];
            hf[i] = best_f;
            i = best;
        }
        hn[i] = node;
        hf[i] = f;
    }
    return top;
}

static inline float astar_heur(int x0, int y0, int x1, int y1, bool diag) {
    int dx = x0 > x1 ? x0 - x1 : x1 - x0;
    int dy = y0 > y1 ? y0 - y1 : y1 - y0;
    if (!diag) return (float)(dx + dy);
    int mn = dx < dy ? dx : dy;
    int mx = dx > dy ? dx : dy;
    return (float)mx + ((float)CK_SQRT2 - 1.0f) * (float)mn;
}

size_t ck_astar_find(ck_astar *a, int w, int h, ck_iv2 start, ck_iv2 goal, ck_astar_cost_fn cost_fn, void *ctx,
                     bool diag, bool no_corner_cut, ck_iv2 *out_path, size_t max_steps) {
    if (w <= 0 || h <= 0) return 0;
    if (start.x < 0 || start.x >= w || start.y < 0 || start.y >= h) return 0;
    if (goal.x < 0 || goal.x >= w || goal.y < 0 || goal.y >= h) return 0;
    if (cost_fn && cost_fn(goal.x, goal.y, ctx) <= 0.0f) return 0;
    if (ck_iv2_eq(start, goal)) {
        if (out_path && max_steps > 0) out_path[0] = start;
        return 1;
    }

    size_t cells = (size_t)w * (size_t)h;
    ck_astar_reserve(a, cells);
    /* Advance stamp by 2: open_st = visited/open, closed_st = open_st + 1 (eliminates separate closed array lookups). */
    if (a->cur_stamp >= UINT32_MAX - 2u) {
        memset(a->stamp, 0, a->grid_cap * sizeof *a->stamp);
        a->cur_stamp = 0;
    }
    uint32_t open_st = a->cur_stamp + 1u;
    uint32_t closed_st = open_st + 1u;
    a->cur_stamp = closed_st;
    a->heap_n = 0;

    uint32_t *stamp = a->stamp;
    float *g_score = a->g_score;
    int32_t *parent = a->parent;

    int32_t start_id = start.y * w + start.x;
    int32_t goal_id = goal.y * w + goal.x;
    stamp[start_id] = open_st;
    g_score[start_id] = 0.0f;
    parent[start_id] = -1;
    astar_heap_push(a, start_id, astar_heur(start.x, start.y, goal.x, goal.y, diag));

    static const int dx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static const int dy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    const int32_t d_off[8] = {1, -1, w, -w, w + 1, w - 1, -w + 1, -w - 1};
    /* Required cardinal passability bits for each diagonal (0:+x, 1:-x, 2:+y, 3:-y). */
    static const uint8_t diag_need[4] = {1u | 4u, 2u | 4u, 1u | 8u, 2u | 8u};
    uint32_t uw = (uint32_t)w, uh = (uint32_t)h;
    bool found = false;

    while (a->heap_n > 0) {
        int32_t cur = astar_heap_pop(a);
        if (stamp[cur] == closed_st) continue;
        stamp[cur] = closed_st;
        if (cur == goal_id) {
            found = true;
            break;
        }
        int cy = cur / w;
        int cx = cur - cy * w;
        float cur_g = g_score[cur];
        uint8_t card_open = 0;

        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if ((uint32_t)nx >= uw || (uint32_t)ny >= uh) continue;
            int32_t nid = cur + d_off[d];
            uint32_t nst = stamp[nid];
            if (nst == closed_st) {
                card_open |= (uint8_t)(1u << d); /* closed nodes were already passable */
                continue;
            }
            float step_cost = cost_fn ? cost_fn(nx, ny, ctx) : 1.0f;
            if (step_cost <= 0.0f) continue;
            card_open |= (uint8_t)(1u << d);
            float ng = cur_g + step_cost;
            if (nst != open_st || ng < g_score[nid]) {
                stamp[nid] = open_st;
                g_score[nid] = ng;
                parent[nid] = cur;
                astar_heap_push(a, nid, ng + astar_heur(nx, ny, goal.x, goal.y, diag));
            }
        }
        if (diag) {
            for (int d = 4; d < 8; d++) {
                if (no_corner_cut && (card_open & diag_need[d - 4]) != diag_need[d - 4]) continue;
                int nx = cx + dx[d], ny = cy + dy[d];
                if ((uint32_t)nx >= uw || (uint32_t)ny >= uh) continue;
                int32_t nid = cur + d_off[d];
                uint32_t nst = stamp[nid];
                if (nst == closed_st) continue;
                float step_cost = cost_fn ? cost_fn(nx, ny, ctx) : 1.0f;
                if (step_cost <= 0.0f) continue;
                float ng = cur_g + step_cost * (float)CK_SQRT2;
                if (nst != open_st || ng < g_score[nid]) {
                    stamp[nid] = open_st;
                    g_score[nid] = ng;
                    parent[nid] = cur;
                    astar_heap_push(a, nid, ng + astar_heur(nx, ny, goal.x, goal.y, true));
                }
            }
        }
    }

    if (!found) return 0;
    size_t len = 0;
    for (int32_t cur = goal_id; cur >= 0; cur = parent[cur]) len++;
    if (out_path && max_steps > 0) {
        size_t idx = len;
        for (int32_t cur = goal_id; cur >= 0; cur = parent[cur]) {
            --idx;
            if (idx < max_steps) {
                int py = cur / w;
                out_path[idx] = (ck_iv2){cur - py * w, py};
            }
        }
    }
    return len;
}

/* ================================ 2D grid multi-source BFS / flow field ================================ */

void ck_grid_bfs_reserve(ck_grid_bfs *b, size_t max_cells) {
    if (max_cells > b->grid_cap) {
        b->dist = ck_realloc(b->dist, max_cells * sizeof *b->dist);
        b->parent = ck_realloc(b->parent, max_cells * sizeof *b->parent);
        b->stamp = ck_realloc(b->stamp, max_cells * sizeof *b->stamp);
        b->queue = ck_realloc(b->queue, max_cells * sizeof *b->queue);
        memset(b->stamp + b->grid_cap, 0, (max_cells - b->grid_cap) * sizeof *b->stamp);
        b->grid_cap = max_cells;
    }
}

void ck_grid_bfs_free(ck_grid_bfs *b) {
    free(b->dist);
    free(b->parent);
    free(b->stamp);
    free(b->queue);
    memset(b, 0, sizeof *b);
}

size_t ck_grid_bfs_run(ck_grid_bfs *b, int w, int h, const ck_iv2 *seeds, size_t seed_count,
                       ck_grid_pass_fn pass_fn, void *ctx, bool diag, bool no_corner_cut, int32_t max_dist) {
    if (w <= 0 || h <= 0) {
        b->w = 0;
        b->h = 0;
        return 0;
    }
    size_t cells = (size_t)w * (size_t)h;
    ck_grid_bfs_reserve(b, cells);
    b->w = w;
    b->h = h;
    b->cur_stamp++;
    if (b->cur_stamp == 0) {
        memset(b->stamp, 0, b->grid_cap * sizeof *b->stamp);
        b->cur_stamp = 1;
    }
    if (!seeds || seed_count == 0) return 0;

    uint32_t st = b->cur_stamp;
    size_t q_tail = 0;
    for (size_t i = 0; i < seed_count; i++) {
        int sx = seeds[i].x, sy = seeds[i].y;
        if (sx < 0 || sx >= w || sy < 0 || sy >= h) continue;
        int32_t id = sy * w + sx;
        if (b->stamp[id] == st) continue;
        if (pass_fn && !pass_fn(sx, sy, ctx)) continue;
        b->stamp[id] = st;
        b->dist[id] = 0;
        b->parent[id] = -1;
        b->queue[q_tail++] = id;
    }

    static const int dx[8] = {1, -1, 0, 0, 1, -1, 1, -1};
    static const int dy[8] = {0, 0, 1, -1, 1, 1, -1, -1};
    const int32_t d_off[8] = {1, -1, w, -w, w + 1, w - 1, -w + 1, -w - 1};
    static const uint8_t diag_need[4] = {1u | 4u, 2u | 4u, 1u | 8u, 2u | 8u};
    uint32_t uw = (uint32_t)w, uh = (uint32_t)h;
    uint32_t *stamp = b->stamp;
    int32_t *dist = b->dist;
    int32_t *parent = b->parent;
    int32_t *queue = b->queue;
    size_t q_head = 0;

    while (q_head < q_tail) {
        int32_t cur = queue[q_head++];
        int32_t cur_d = dist[cur];
        if (max_dist > 0 && cur_d >= max_dist) break;
        int cy = cur / w;
        int cx = cur - cy * w;
        int32_t next_d = cur_d + 1;
        uint8_t card_open = 0;

        for (int d = 0; d < 4; d++) {
            int nx = cx + dx[d], ny = cy + dy[d];
            if ((uint32_t)nx >= uw || (uint32_t)ny >= uh) continue;
            int32_t nid = cur + d_off[d];
            if (stamp[nid] == st) {
                card_open |= (uint8_t)(1u << d);
                continue;
            }
            if (pass_fn && !pass_fn(nx, ny, ctx)) continue;
            card_open |= (uint8_t)(1u << d);
            stamp[nid] = st;
            dist[nid] = next_d;
            parent[nid] = cur;
            queue[q_tail++] = nid;
        }
        if (diag) {
            for (int d = 4; d < 8; d++) {
                if (no_corner_cut && (card_open & diag_need[d - 4]) != diag_need[d - 4]) continue;
                int nx = cx + dx[d], ny = cy + dy[d];
                if ((uint32_t)nx >= uw || (uint32_t)ny >= uh) continue;
                int32_t nid = cur + d_off[d];
                if (stamp[nid] == st) continue;
                if (pass_fn && !pass_fn(nx, ny, ctx)) continue;
                stamp[nid] = st;
                dist[nid] = next_d;
                parent[nid] = cur;
                queue[q_tail++] = nid;
            }
        }
    }
    return q_tail;
}

int32_t ck_grid_bfs_dist(const ck_grid_bfs *b, int x, int y) {
    if (x < 0 || x >= b->w || y < 0 || y >= b->h) return -1;
    int32_t id = y * b->w + x;
    return b->stamp[id] == b->cur_stamp ? b->dist[id] : -1;
}

ck_iv2 ck_grid_bfs_next(const ck_grid_bfs *b, int x, int y) {
    if (x < 0 || x >= b->w || y < 0 || y >= b->h) return (ck_iv2){x, y};
    int32_t id = y * b->w + x;
    if (b->stamp[id] != b->cur_stamp || b->parent[id] < 0) return (ck_iv2){x, y};
    int32_t p = b->parent[id];
    return (ck_iv2){p % b->w, p / b->w};
}

/* ================================ procedural gradient noise ================================ */

static inline uint32_t hash_mix(uint32_t h) {
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

static inline uint32_t hash2(int32_t x, int32_t y, uint32_t seed) {
    return hash_mix((uint32_t)x * 374761393u + (uint32_t)y * 668265263u + seed * 1442695041u);
}

static inline uint32_t hash3(int32_t x, int32_t y, int32_t z, uint32_t seed) {
    return hash_mix((uint32_t)x * 374761393u + (uint32_t)y * 668265263u + (uint32_t)z * 2147483647u + seed * 1442695041u);
}

uint32_t ck_hash2i(int32_t x, int32_t y, uint32_t seed) { return hash2(x, y, seed); }
uint32_t ck_hash3i(int32_t x, int32_t y, int32_t z, uint32_t seed) { return hash3(x, y, z, seed); }
float ck_hash2f(int32_t x, int32_t y, uint32_t seed) { return (float)(hash2(x, y, seed) >> 8) * (1.0f / 16777216.0f); }
float ck_hash3f(int32_t x, int32_t y, int32_t z, uint32_t seed) { return (float)(hash3(x, y, z, seed) >> 8) * (1.0f / 16777216.0f); }

static inline float fade(float t) { return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f); }
static inline float nlerp(float a, float b, float t) { return a + (b - a) * t; }

/* Branchless gradient lookup tables: eliminates ~90% branch mispredictions from random-hash switches. */
static const float g2_x[8] = {1, -1, 1, -1, 1, -1, 0, 0};
static const float g2_y[8] = {1, 1, -1, -1, 0, 0, 1, -1};
static inline float grad2(uint32_t h, float x, float y) {
    uint32_t i = h & 7u;
    return g2_x[i] * x + g2_y[i] * y;
}

static const float g3_x[16] = {1, -1, 1, -1, 1, -1, 1, -1, 0, 0, 0, 0, 1, 0, -1, 0};
static const float g3_y[16] = {1, 1, -1, -1, 0, 0, 0, 0, 1, -1, 1, -1, 1, -1, 1, -1};
static const float g3_z[16] = {0, 0, 0, 0, 1, 1, -1, -1, 1, 1, -1, -1, 0, 1, 0, -1};
static inline float grad3(uint32_t h, float x, float y, float z) {
    uint32_t i = h & 15u;
    return g3_x[i] * x + g3_y[i] * y + g3_z[i] * z;
}

static inline float noise2_core(float x, float y, uint32_t seed) {
    int32_t xi = fast_floori(x), yi = fast_floori(y);
    float xf = x - (float)xi, yf = y - (float)yi;
    float u = fade(xf), v = fade(yf);
    uint32_t hx0 = (uint32_t)xi * 374761393u + seed * 1442695041u;
    uint32_t hx1 = hx0 + 374761393u;
    uint32_t hy0 = (uint32_t)yi * 668265263u;
    uint32_t hy1 = hy0 + 668265263u;
    float n00 = grad2(hash_mix(hx0 + hy0), xf, yf);
    float n10 = grad2(hash_mix(hx1 + hy0), xf - 1.0f, yf);
    float n01 = grad2(hash_mix(hx0 + hy1), xf, yf - 1.0f);
    float n11 = grad2(hash_mix(hx1 + hy1), xf - 1.0f, yf - 1.0f);
    return nlerp(nlerp(n00, n10, u), nlerp(n01, n11, u), v);
}

static inline float noise3_core(float x, float y, float z, uint32_t seed) {
    int32_t xi = fast_floori(x), yi = fast_floori(y), zi = fast_floori(z);
    float xf = x - (float)xi, yf = y - (float)yi, zf = z - (float)zi;
    float u = fade(xf), v = fade(yf), w = fade(zf);
    uint32_t hx0 = (uint32_t)xi * 374761393u + seed * 1442695041u;
    uint32_t hx1 = hx0 + 374761393u;
    uint32_t hy0 = (uint32_t)yi * 668265263u;
    uint32_t hy1 = hy0 + 668265263u;
    uint32_t hz0 = (uint32_t)zi * 2147483647u;
    uint32_t hz1 = hz0 + 2147483647u;
    float xf1 = xf - 1.0f, yf1 = yf - 1.0f, zf1 = zf - 1.0f;
    float n000 = grad3(hash_mix(hx0 + hy0 + hz0), xf, yf, zf);
    float n100 = grad3(hash_mix(hx1 + hy0 + hz0), xf1, yf, zf);
    float n010 = grad3(hash_mix(hx0 + hy1 + hz0), xf, yf1, zf);
    float n110 = grad3(hash_mix(hx1 + hy1 + hz0), xf1, yf1, zf);
    float n001 = grad3(hash_mix(hx0 + hy0 + hz1), xf, yf, zf1);
    float n101 = grad3(hash_mix(hx1 + hy0 + hz1), xf1, yf, zf1);
    float n011 = grad3(hash_mix(hx0 + hy1 + hz1), xf, yf1, zf1);
    float n111 = grad3(hash_mix(hx1 + hy1 + hz1), xf1, yf1, zf1);
    float x00 = nlerp(n000, n100, u), x10 = nlerp(n010, n110, u);
    float x01 = nlerp(n001, n101, u), x11 = nlerp(n011, n111, u);
    return nlerp(nlerp(x00, x10, v), nlerp(x01, x11, v), w);
}

float ck_noise2(float x, float y, uint32_t seed) { return noise2_core(x, y, seed); }

float ck_noise2_tile(float x, float y, int period_x, int period_y, uint32_t seed) {
    if (period_x <= 0) period_x = 1;
    if (period_y <= 0) period_y = 1;
    int32_t xi = fast_floori(x), yi = fast_floori(y);
    float xf = x - (float)xi, yf = y - (float)yi;
    float u = fade(xf), v = fade(yf);
    int32_t x0 = (int32_t)ck_mod(xi, period_x), x1 = x0 + 1 == period_x ? 0 : x0 + 1;
    int32_t y0 = (int32_t)ck_mod(yi, period_y), y1 = y0 + 1 == period_y ? 0 : y0 + 1;
    uint32_t base = seed * 1442695041u;
    uint32_t hx0 = (uint32_t)x0 * 374761393u + base;
    uint32_t hx1 = (uint32_t)x1 * 374761393u + base;
    uint32_t hy0 = (uint32_t)y0 * 668265263u;
    uint32_t hy1 = (uint32_t)y1 * 668265263u;
    float n00 = grad2(hash_mix(hx0 + hy0), xf, yf);
    float n10 = grad2(hash_mix(hx1 + hy0), xf - 1.0f, yf);
    float n01 = grad2(hash_mix(hx0 + hy1), xf, yf - 1.0f);
    float n11 = grad2(hash_mix(hx1 + hy1), xf - 1.0f, yf - 1.0f);
    return nlerp(nlerp(n00, n10, u), nlerp(n01, n11, u), v);
}

float ck_noise3(float x, float y, float z, uint32_t seed) { return noise3_core(x, y, z, seed); }

float ck_fbm2(float x, float y, int octaves, float lacunarity, float gain, uint32_t seed) {
    if (octaves <= 0) return 0.0f;
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; i++) {
        sum += amp * noise2_core(x * freq, y * freq, seed + (uint32_t)i * 1013u);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float ck_fbm3(float x, float y, float z, int octaves, float lacunarity, float gain, uint32_t seed) {
    if (octaves <= 0) return 0.0f;
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; i++) {
        sum += amp * noise3_core(x * freq, y * freq, z * freq, seed + (uint32_t)i * 1013u);
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}

float ck_ridged2(float x, float y, int octaves, float lacunarity, float gain, uint32_t seed) {
    if (octaves <= 0) return 0.0f;
    float sum = 0.0f, amp = 1.0f, freq = 1.0f, norm = 0.0f;
    for (int i = 0; i < octaves; i++) {
        float n = 1.0f - ck_fabsf(noise2_core(x * freq, y * freq, seed + (uint32_t)i * 1013u));
        sum += amp * n * n;
        norm += amp;
        amp *= gain;
        freq *= lacunarity;
    }
    return norm > 0.0f ? sum / norm : 0.0f;
}
