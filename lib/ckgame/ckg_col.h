/* ckg_col.h - 2D/3D shapes, overlap & penetration (MTV), raycasts, swept AABB, 2D grid DDA/LOS and 2D spatial hash grid.
   Part of ckit::game.

   Boundary & MTV conventions:
     - ck_overlaps_* tests are closed (<=): touching boundaries return true.
     - ck_col_* MTV tests require strict penetration (depth > 0): merely touching boundaries return hit = false.
     - For ck_hit2/ck_hit3 from ck_col_A_B(a, b), `normal` points from B toward A, so moving A by
       `ck_v2_scale(hit.normal, hit.depth)` separates A from B cleanly. */
#ifndef CKIT_CKG_COL_H
#define CKIT_CKG_COL_H

#include "ckgame/ckg_math.h"

/* ================================ 2D shapes ================================ */

typedef struct {
    ck_v2 min, max;
} ck_rect;

typedef struct {
    ck_v2 center;
    float r;
} ck_circle;

typedef struct {
    ck_v2 a, b;
} ck_seg2;

typedef struct {
    ck_v2 a, b;
    float r;
} ck_capsule2;

typedef struct {
    ck_v2 origin, dir; /* dir need not be unit length, though unit dir gives t in world units */
} ck_ray2;

typedef struct {
    bool hit;
    ck_v2 normal; /* pushes shape A out of shape B */
    float depth;
    ck_v2 point;
} ck_hit2;

typedef struct {
    bool hit;
    float t; /* parameter along ray (0..1 for swept delta, >= 0 for raycast) */
    ck_v2 point, normal;
} ck_ray_hit2;

static inline ck_rect ck_rect_xywh(float x, float y, float w, float h) { return (ck_rect){{x, y}, {x + w, y + h}}; }
static inline ck_rect ck_rect_center(ck_v2 c, ck_v2 size) {
    ck_v2 half = ck_v2_scale(size, 0.5f);
    return (ck_rect){ck_v2_sub(c, half), ck_v2_add(c, half)};
}
static inline ck_v2 ck_rect_size(ck_rect r) { return ck_v2_sub(r.max, r.min); }
static inline ck_v2 ck_rect_mid(ck_rect r) { return ck_v2_scale(ck_v2_add(r.min, r.max), 0.5f); }
static inline ck_rect ck_rect_expand(ck_rect r, float pad) {
    return (ck_rect){{r.min.x - pad, r.min.y - pad}, {r.max.x + pad, r.max.y + pad}};
}
static inline ck_rect ck_rect_union(ck_rect a, ck_rect b) { return (ck_rect){ck_v2_min(a.min, b.min), ck_v2_max(a.max, b.max)}; }
static inline bool ck_rect_has_point(ck_rect r, ck_v2 p) {
    return p.x >= r.min.x && p.x <= r.max.x && p.y >= r.min.y && p.y <= r.max.y;
}
static inline bool ck_circle_has_point(ck_circle c, ck_v2 p) { return ck_v2_dist_sq(c.center, p) <= c.r * c.r; }

/* Closest point on segment ab to p. */
ck_v2 ck_seg2_closest(ck_seg2 s, ck_v2 p);

/* 2D boolean overlaps */
static inline bool ck_overlaps_rect_rect(ck_rect a, ck_rect b) {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y;
}
static inline bool ck_overlaps_circle_circle(ck_circle a, ck_circle b) {
    float rr = a.r + b.r;
    return ck_v2_dist_sq(a.center, b.center) <= rr * rr;
}
bool ck_overlaps_circle_rect(ck_circle c, ck_rect r);

/* 2D penetration / MTV */
ck_hit2 ck_col_rect_rect(ck_rect a, ck_rect b);
ck_hit2 ck_col_circle_circle(ck_circle a, ck_circle b);
ck_hit2 ck_col_circle_rect(ck_circle c, ck_rect r);
ck_hit2 ck_col_capsule2_capsule2(ck_capsule2 a, ck_capsule2 b);
bool ck_col_seg2_seg2(ck_seg2 a, ck_seg2 b, ck_v2 *out_point);

/* 2D raycasts (t >= 0, up to max_t if max_t > 0) */
ck_ray_hit2 ck_ray2_rect(ck_ray2 ray, ck_rect r, float max_t);
ck_ray_hit2 ck_ray2_circle(ck_ray2 ray, ck_circle c, float max_t);
ck_ray_hit2 ck_ray2_seg2(ck_ray2 ray, ck_seg2 s, float max_t);

/* Swept 2D AABB: moving rect translated by delta against static target. Returns hit with t in [0, 1]. */
ck_ray_hit2 ck_sweep_rect(ck_rect moving, ck_v2 delta, ck_rect target);

/* ================================ 2D grid line, DDA raycast & LOS ================================ */

typedef bool (*ck_grid_visit_fn)(int x, int y, void *ctx);
typedef bool (*ck_grid_solid_fn)(int x, int y, void *ctx);

typedef struct {
    bool hit;
    ck_iv2 cell;
    ck_iv2 normal; /* face normal of entered cell, or {0, 0} if origin starts inside a solid cell */
    float t;       /* ray parameter along dir */
} ck_grid_ray_hit;

/* Bresenham integer line from a to b (inclusive). Stops early if visit returns false. Returns visited cell count. */
int ck_grid_line(ck_iv2 a, ck_iv2 b, ck_grid_visit_fn visit, void *ctx);
/* 2D Amanatides-Woo DDA raycast in unit tile coords where cell (x, y) spans [x, x+1) x [y, y+1).
   Handles zero dir and starting inside a solid cell (hit=true, t=0, normal={0,0}). */
ck_grid_ray_hit ck_grid_raycast(ck_v2 origin, ck_v2 dir, float max_t, ck_grid_solid_fn is_solid, void *ctx);
/* Strict no-wall-peek line of sight between cell centers (a + 0.5) and (b + 0.5). Exact integer supercover DDA:
   blocks on solid endpoints, solid intermediate cells, and diagonal corner touches where either adjacent cell is solid. */
bool ck_grid_los(ck_iv2 a, ck_iv2 b, ck_grid_solid_fn is_solid, void *ctx);

/* ================================ 3D shapes ================================ */

typedef struct {
    ck_v3 min, max;
} ck_box;

typedef struct {
    ck_v3 center;
    float r;
} ck_sphere;

typedef struct {
    ck_v3 a, b;
    float r;
} ck_capsule3;

typedef struct {
    ck_v3 origin, dir;
} ck_ray3;

typedef struct {
    ck_v3 normal; /* unit normal */
    float d;      /* plane equation: dot(normal, p) = d */
} ck_plane;

typedef struct {
    bool hit;
    ck_v3 normal; /* pushes shape A out of shape B */
    float depth;
    ck_v3 point;
} ck_hit3;

typedef struct {
    bool hit;
    float t;
    ck_v3 point, normal;
} ck_ray_hit3;

static inline ck_box ck_box_center(ck_v3 c, ck_v3 size) {
    ck_v3 half = ck_v3_scale(size, 0.5f);
    return (ck_box){ck_v3_sub(c, half), ck_v3_add(c, half)};
}
static inline ck_v3 ck_box_size(ck_box b) { return ck_v3_sub(b.max, b.min); }
static inline ck_v3 ck_box_mid(ck_box b) { return ck_v3_scale(ck_v3_add(b.min, b.max), 0.5f); }
static inline ck_box ck_box_union(ck_box a, ck_box b) { return (ck_box){ck_v3_min(a.min, b.min), ck_v3_max(a.max, b.max)}; }
static inline bool ck_box_has_point(ck_box b, ck_v3 p) {
    return p.x >= b.min.x && p.x <= b.max.x && p.y >= b.min.y && p.y <= b.max.y && p.z >= b.min.z && p.z <= b.max.z;
}
static inline bool ck_sphere_has_point(ck_sphere s, ck_v3 p) { return ck_v3_dist_sq(s.center, p) <= s.r * s.r; }
static inline ck_plane ck_plane_point_normal(ck_v3 point, ck_v3 normal) {
    ck_v3 n = ck_v3_norm(normal);
    return (ck_plane){n, ck_v3_dot(n, point)};
}

/* 3D boolean overlaps */
static inline bool ck_overlaps_box_box(ck_box a, ck_box b) {
    return a.min.x <= b.max.x && a.max.x >= b.min.x && a.min.y <= b.max.y && a.max.y >= b.min.y &&
           a.min.z <= b.max.z && a.max.z >= b.min.z;
}
static inline bool ck_overlaps_sphere_sphere(ck_sphere a, ck_sphere b) {
    float rr = a.r + b.r;
    return ck_v3_dist_sq(a.center, b.center) <= rr * rr;
}
bool ck_overlaps_sphere_box(ck_sphere s, ck_box b);

/* 3D penetration / MTV */
ck_hit3 ck_col_box_box(ck_box a, ck_box b);
ck_hit3 ck_col_sphere_sphere(ck_sphere a, ck_sphere b);
ck_hit3 ck_col_sphere_box(ck_sphere s, ck_box b);
ck_hit3 ck_col_capsule3_capsule3(ck_capsule3 a, ck_capsule3 b);

/* 3D raycasts (t >= 0, up to max_t if max_t > 0) */
ck_ray_hit3 ck_ray3_box(ck_ray3 ray, ck_box b, float max_t);
ck_ray_hit3 ck_ray3_sphere(ck_ray3 ray, ck_sphere s, float max_t);
ck_ray_hit3 ck_ray3_plane(ck_ray3 ray, ck_plane pl, float max_t);

/* ================================ 2D spatial hash grid ================================
   Fast broad-phase for 2D games. Zero-initialized with {0}; call ck_spatial_clear each frame before inserting
   active entities. No heap allocations per frame once warmed up. */

typedef struct {
    int32_t cx, cy;
    uint32_t id;
    int32_t next; /* index in entries, or -1 */
    uint8_t multi; /* 1 if entity spans >1 cell (needs dedup on query), 0 if single-cell */
} ck_spatial_entry_;

typedef struct {
    float cell_size;
    float inv_cell;
    int32_t *buckets; /* hash table of bucket heads (-1 = empty) */
    size_t bucket_cap;
    ck_spatial_entry_ *entries;
    size_t entry_n, entry_cap;
    /* Dedup stamps for query results (open-addressed set of visited IDs, stamped by query_gen) */
    uint32_t *seen_id;
    uint32_t *seen_gen;
    size_t seen_cap;
    uint32_t query_gen;
} ck_spatial;

void ck_spatial_init(ck_spatial *s, float cell_size);
void ck_spatial_reserve(ck_spatial *s, size_t expected_entries);
void ck_spatial_clear(ck_spatial *s);
void ck_spatial_free(ck_spatial *s);
void ck_spatial_insert(ck_spatial *s, uint32_t id, ck_rect bounds);
/* Writes up to max_ids unique IDs whose bounds overlap the cells covered by area. Returns count written. */
size_t ck_spatial_query(ck_spatial *s, ck_rect area, uint32_t *out_ids, size_t max_ids);

#endif
