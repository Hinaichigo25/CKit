/* ckg_data.h - generational handle pool (slot map), weighted random, shuffle bag, 2D A* pathfinding and
   deterministic 2D/3D gradient noise. Part of ckit::game.

   Every container starts empty with {0} (or its _init) and grows with ck_alloc, with _reserve() so hot loops
   do zero heap allocations once warmed up. */
#ifndef CKIT_CKG_DATA_H
#define CKIT_CKG_DATA_H

#include "ckgame/ckg_math.h"

/* ================================ generational handle pool ================================
   Stores fixed-size items densely for fast iteration while handing out generation-stamped handles that detect
   use-after-free in O(1). A handle with gen == 0 is always invalid (CK_HANDLE_NONE). */

typedef struct {
    uint32_t idx;
    uint32_t gen;
} ck_handle;

#define CK_HANDLE_NONE ((ck_handle){0, 0})

static inline bool ck_handle_eq(ck_handle a, ck_handle b) { return a.idx == b.idx && a.gen == b.gen; }
static inline bool ck_handle_valid(ck_handle h) { return h.gen != 0; }

typedef struct {
    size_t elem_size;
    uint8_t *dense;       /* count * elem_size packed items */
    uint32_t *dense_slot; /* dense index -> sparse slot index */
    size_t count, dense_cap;

    uint32_t *sparse_dense; /* sparse slot -> dense index (or next free slot when dead) */
    uint32_t *sparse_gen;   /* generation counter per slot (starts at 1) */
    uint8_t *sparse_alive;  /* 1 if live, 0 if on free list */
    size_t slot_n, slot_cap;
    uint32_t free_head; /* 0 when empty; otherwise free_slot + 1 (1-based for {0} zero-init safety) */
} ck_pool;

void ck_pool_init(ck_pool *p, size_t elem_size);
void ck_pool_reserve(ck_pool *p, size_t cap);
void ck_pool_clear(ck_pool *p);
void ck_pool_free(ck_pool *p);
/* Allocates one zeroed item and returns its handle. If out_ptr != NULL, writes a pointer to the item. */
ck_handle ck_pool_add(ck_pool *p, void **out_ptr);
/* Frees the item if handle is live (returns true). Stale handles return false safely. */
bool ck_pool_remove(ck_pool *p, ck_handle h);
bool ck_pool_alive(const ck_pool *p, ck_handle h);
void *ck_pool_get(const ck_pool *p, ck_handle h); /* NULL if stale */
/* Dense iteration: 0 <= i < ck_pool_count(p). */
static inline size_t ck_pool_count(const ck_pool *p) { return p->count; }
static inline void *ck_pool_at(const ck_pool *p, size_t i) { return p->dense + i * p->elem_size; }
ck_handle ck_pool_handle_at(const ck_pool *p, size_t dense_index);

/* ================================ weighted random table ================================ */

typedef struct {
    float *weights;
    float *prefix;
    size_t n, cap;
    float total;
    bool dirty;
} ck_weighted;

void ck_weighted_reserve(ck_weighted *w, size_t cap);
void ck_weighted_clear(ck_weighted *w);
void ck_weighted_free(ck_weighted *w);
/* Adds an item with weight (negative weights are clamped to 0). Returns its 0-based index. */
size_t ck_weighted_add(ck_weighted *w, float weight);
void ck_weighted_set(ck_weighted *w, size_t index, float weight);
/* Returns an index in [0, w->n) proportional to weight, or SIZE_MAX if empty or total weight == 0. */
size_t ck_weighted_pick(ck_weighted *w, ck_rand *rng);

/* ================================ shuffle bag ================================
   Draws every item once in a random order before refilling and reshuffling (Tetris-style fair RNG). */

typedef struct {
    uint32_t *items;
    size_t n, cap;
    size_t pos;
} ck_bag;

void ck_bag_reserve(ck_bag *b, size_t cap);
void ck_bag_clear(ck_bag *b);
void ck_bag_free(ck_bag *b);
void ck_bag_add(ck_bag *b, uint32_t value, uint32_t copies);
/* Convenience: fills bag with 0, 1, ..., count - 1 (one copy each). */
void ck_bag_fill_range(ck_bag *b, uint32_t count);
/* Draws the next value; returns 0 if empty. */
uint32_t ck_bag_next(ck_bag *b, ck_rand *rng);
/* Draws the next value into *out_value; returns false if empty (distinguishes empty from value 0). */
bool ck_bag_try_next(ck_bag *b, ck_rand *rng, uint32_t *out_value);

/* ================================ 2D grid A* pathfinding ================================
   Reusable workspace ({0} zero-init). Zero allocations per query once grid size has been seen.
   cost_fn(x, y, ctx): return <= 0 for blocked/impassable tile, or >= 1.0f for movement cost (1.0f for uniform grid).
   Note: the heuristic assumes cost_fn >= 1.0f for admissibility/optimality; values in (0, 1) may produce suboptimal paths. */

typedef float (*ck_astar_cost_fn)(int x, int y, void *ctx);

typedef struct {
    float *g_score;
    int32_t *parent;
    uint32_t *stamp;
    uint8_t *closed;
    size_t grid_cap;
    uint32_t cur_stamp;

    int32_t *heap_node;
    float *heap_f;
    size_t heap_n, heap_cap;
} ck_astar;

void ck_astar_reserve(ck_astar *a, size_t max_cells);
void ck_astar_free(ck_astar *a);
/* Finds shortest path from start to goal on a w x h grid. Writes up to min(len, max_steps) steps from start toward
   goal into out_path (if out_path && max_steps > 0). Returns total path length (> 0 if reachable, even when
   len > max_steps so callers can detect truncation), or 0 only when unreachable or invalid input.
   If diag is true, 8-way movement is enabled (diagonal cost = cost * sqrt(2)); if no_corner_cut is also true,
   a diagonal step requires both adjacent orthogonal tiles to be passable. */
size_t ck_astar_find(ck_astar *a, int w, int h, ck_iv2 start, ck_iv2 goal, ck_astar_cost_fn cost_fn, void *ctx,
                     bool diag, bool no_corner_cut, ck_iv2 *out_path, size_t max_steps);

/* ================================ 2D grid multi-source BFS / flow field ================================
   Reusable workspace ({0} zero-init). Zero allocations per query once grid size has been seen.
   Computes unweighted shortest-step distance and parent pointers from one or more seed cells. */

typedef bool (*ck_grid_pass_fn)(int x, int y, void *ctx);

typedef struct {
    int32_t *dist;
    int32_t *parent;
    uint32_t *stamp;
    int32_t *queue;
    size_t grid_cap;
    uint32_t cur_stamp;
    int w, h;
} ck_grid_bfs;

void ck_grid_bfs_reserve(ck_grid_bfs *b, size_t max_cells);
void ck_grid_bfs_free(ck_grid_bfs *b);
/* Runs multi-source BFS from seeds[0..seed_count-1]. pass_fn == NULL treats all cells as passable.
   max_dist <= 0 means unlimited distance. Returns total number of reachable cells visited. */
size_t ck_grid_bfs_run(ck_grid_bfs *b, int w, int h, const ck_iv2 *seeds, size_t seed_count,
                       ck_grid_pass_fn pass_fn, void *ctx, bool diag, bool no_corner_cut, int32_t max_dist);
/* Returns distance in steps from (x, y) to the nearest seed, or -1 if unreachable or out of bounds. */
int32_t ck_grid_bfs_dist(const ck_grid_bfs *b, int x, int y);
/* Returns the parent cell one step closer to the nearest seed, or (x, y) if seed, unreachable, or out of bounds. */
ck_iv2 ck_grid_bfs_next(const ck_grid_bfs *b, int x, int y);

/* ================================ stateless coordinate hash ================================
   Deterministic bit-reproducible integer coordinate hashes for procedural variation and dithering. */

uint32_t ck_hash2i(int32_t x, int32_t y, uint32_t seed);
uint32_t ck_hash3i(int32_t x, int32_t y, int32_t z, uint32_t seed);
float ck_hash2f(int32_t x, int32_t y, uint32_t seed); /* uniform in [0, 1) */
float ck_hash3f(int32_t x, int32_t y, int32_t z, uint32_t seed); /* uniform in [0, 1) */

/* ================================ procedural gradient noise ================================
   Deterministic seeded Perlin gradient noise in [-1, 1], bit-reproducible across platforms. */

float ck_noise2(float x, float y, uint32_t seed);
float ck_noise3(float x, float y, float z, uint32_t seed);
/* Seamless tiling 2D noise repeating every (period_x, period_y) units (both >= 1). */
float ck_noise2_tile(float x, float y, int period_x, int period_y, uint32_t seed);
/* Fractal Brownian motion (normalized to roughly [-1, 1]). Typical: octaves=4, lacunarity=2.0f, gain=0.5f. */
float ck_fbm2(float x, float y, int octaves, float lacunarity, float gain, uint32_t seed);
float ck_fbm3(float x, float y, float z, int octaves, float lacunarity, float gain, uint32_t seed);
/* Ridged multifractal noise in [0, 1] (good for mountains, lightning, cracks). */
float ck_ridged2(float x, float y, int octaves, float lacunarity, float gain, uint32_t seed);

#endif
