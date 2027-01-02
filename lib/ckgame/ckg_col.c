/* ckg_col.c - 2D/3D collision, raycasts, swept AABB and 2D spatial hash grid. See ckg_col.h. */
#include "ckgame/ckg_col.h"

#include <stdlib.h>
#include <string.h>

static inline int32_t fast_floori(float x) {
    int32_t i = (int32_t)x;
    return i - (x < (float)i);
}

/* ================================ 2D collision ================================ */

ck_v2 ck_seg2_closest(ck_seg2 s, ck_v2 p) {
    ck_v2 ab = ck_v2_sub(s.b, s.a);
    float l2 = ck_v2_len_sq(ab);
    if (l2 <= 0.0f) return s.a;
    float t = ck_clamp01f(ck_v2_dot(ck_v2_sub(p, s.a), ab) / l2);
    return ck_v2_add(s.a, ck_v2_scale(ab, t));
}

bool ck_overlaps_circle_rect(ck_circle c, ck_rect r) {
    ck_v2 closest = ck_v2_clamp(c.center, r.min, r.max);
    return ck_v2_dist_sq(c.center, closest) <= c.r * c.r;
}

ck_hit2 ck_col_rect_rect(ck_rect a, ck_rect b) {
    ck_hit2 h = {0};
    float ox1 = b.max.x - a.min.x, ox2 = a.max.x - b.min.x;
    if (ox1 <= 0.0f || ox2 <= 0.0f) return h;
    float oy1 = b.max.y - a.min.y, oy2 = a.max.y - b.min.y;
    if (oy1 <= 0.0f || oy2 <= 0.0f) return h;
    float ox = ox1 < ox2 ? ox1 : ox2;
    float oy = oy1 < oy2 ? oy1 : oy2;
    h.hit = true;
    if (ox < oy) {
        h.depth = ox;
        h.normal = ox1 < ox2 ? (ck_v2){1.0f, 0.0f} : (ck_v2){-1.0f, 0.0f};
        float px = ox1 < ox2 ? a.min.x : a.max.x;
        float py = (ck_fmaxf(a.min.y, b.min.y) + ck_fminf(a.max.y, b.max.y)) * 0.5f;
        h.point = (ck_v2){px, py};
    } else {
        h.depth = oy;
        h.normal = oy1 < oy2 ? (ck_v2){0.0f, 1.0f} : (ck_v2){0.0f, -1.0f};
        float px = (ck_fmaxf(a.min.x, b.min.x) + ck_fminf(a.max.x, b.max.x)) * 0.5f;
        float py = oy1 < oy2 ? a.min.y : a.max.y;
        h.point = (ck_v2){px, py};
    }
    return h;
}

ck_hit2 ck_col_circle_circle(ck_circle a, ck_circle b) {
    ck_hit2 h = {0};
    ck_v2 d = ck_v2_sub(a.center, b.center);
    float dist_sq = ck_v2_len_sq(d);
    float rr = a.r + b.r;
    if (dist_sq >= rr * rr) return h;
    h.hit = true;
    if (dist_sq <= 1e-12f) {
        h.normal = (ck_v2){1.0f, 0.0f};
        h.depth = rr;
        h.point = a.center;
        return h;
    }
    float dist = ck_sqrtf(dist_sq);
    h.normal = ck_v2_scale(d, 1.0f / dist);
    h.depth = rr - dist;
    h.point = ck_v2_add(b.center, ck_v2_scale(h.normal, b.r));
    return h;
}

ck_hit2 ck_col_circle_rect(ck_circle c, ck_rect r) {
    ck_hit2 h = {0};
    ck_v2 closest = ck_v2_clamp(c.center, r.min, r.max);
    ck_v2 d = ck_v2_sub(c.center, closest);
    float dist_sq = ck_v2_len_sq(d);
    if (dist_sq >= c.r * c.r) return h;
    h.hit = true;
    if (dist_sq > 1e-12f) {
        float dist = ck_sqrtf(dist_sq);
        h.normal = ck_v2_scale(d, 1.0f / dist);
        h.depth = c.r - dist;
        h.point = closest;
        return h;
    }
    /* Circle center is inside the rectangle: push out along nearest edge. */
    float dl = c.center.x - r.min.x, dr = r.max.x - c.center.x;
    float dt = c.center.y - r.min.y, db = r.max.y - c.center.y;
    float min_d = dl;
    h.normal = (ck_v2){-1.0f, 0.0f};
    h.point = (ck_v2){r.min.x, c.center.y};
    if (dr < min_d) min_d = dr, h.normal = (ck_v2){1.0f, 0.0f}, h.point = (ck_v2){r.max.x, c.center.y};
    if (dt < min_d) min_d = dt, h.normal = (ck_v2){0.0f, -1.0f}, h.point = (ck_v2){c.center.x, r.min.y};
    if (db < min_d) min_d = db, h.normal = (ck_v2){0.0f, 1.0f}, h.point = (ck_v2){c.center.x, r.max.y};
    h.depth = min_d + c.r;
    return h;
}

static void closest_seg2_seg2(ck_v2 p1, ck_v2 q1, ck_v2 p2, ck_v2 q2, ck_v2 *c1, ck_v2 *c2) {
    ck_v2 d1 = ck_v2_sub(q1, p1), d2 = ck_v2_sub(q2, p2), r = ck_v2_sub(p1, p2);
    float a = ck_v2_dot(d1, d1), e = ck_v2_dot(d2, d2), f = ck_v2_dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= 1e-12f && e <= 1e-12f) {
        *c1 = p1, *c2 = p2;
        return;
    }
    if (a <= 1e-12f) {
        t = ck_clamp01f(f / e);
    } else {
        float c = ck_v2_dot(d1, r);
        if (e <= 1e-12f) {
            s = ck_clamp01f(-c / a);
        } else {
            float b = ck_v2_dot(d1, d2);
            float denom = a * e - b * b;
            s = denom != 0.0f ? ck_clamp01f((b * f - c * e) / denom) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = ck_clamp01f(-c / a);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = ck_clamp01f((b - c) / a);
            }
        }
    }
    *c1 = ck_v2_add(p1, ck_v2_scale(d1, s));
    *c2 = ck_v2_add(p2, ck_v2_scale(d2, t));
}

ck_hit2 ck_col_capsule2_capsule2(ck_capsule2 a, ck_capsule2 b) {
    ck_v2 c1, c2;
    closest_seg2_seg2(a.a, a.b, b.a, b.b, &c1, &c2);
    return ck_col_circle_circle((ck_circle){c1, a.r}, (ck_circle){c2, b.r});
}

bool ck_col_seg2_seg2(ck_seg2 a, ck_seg2 b, ck_v2 *out_point) {
    ck_v2 r = ck_v2_sub(a.b, a.a), s = ck_v2_sub(b.b, b.a);
    float rxs = ck_v2_cross(r, s);
    if (ck_fabsf(rxs) <= 1e-12f) return false;
    ck_v2 qmp = ck_v2_sub(b.a, a.a);
    float inv = 1.0f / rxs;
    float t = ck_v2_cross(qmp, s) * inv;
    float u = ck_v2_cross(qmp, r) * inv;
    if (t < 0.0f || t > 1.0f || u < 0.0f || u > 1.0f) return false;
    if (out_point) *out_point = ck_v2_add(a.a, ck_v2_scale(r, t));
    return true;
}

ck_ray_hit2 ck_ray2_rect(ck_ray2 ray, ck_rect r, float max_t) {
    ck_ray_hit2 h = {0};
    float tmin = 0.0f, tmax = max_t > 0.0f ? max_t : 1e30f;
    ck_v2 hit_n = {0, 0};

    if (ck_fabsf(ray.dir.x) <= 1e-12f) {
        if (ray.origin.x < r.min.x || ray.origin.x > r.max.x) return h;
    } else {
        float inv = 1.0f / ray.dir.x;
        float t1 = (r.min.x - ray.origin.x) * inv, t2 = (r.max.x - ray.origin.x) * inv;
        float ns = -1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2, t2 = tmp, ns = 1.0f; }
        if (t1 > tmin) tmin = t1, hit_n = (ck_v2){ns, 0.0f};
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return h;
    }
    if (ck_fabsf(ray.dir.y) <= 1e-12f) {
        if (ray.origin.y < r.min.y || ray.origin.y > r.max.y) return h;
    } else {
        float inv = 1.0f / ray.dir.y;
        float t1 = (r.min.y - ray.origin.y) * inv, t2 = (r.max.y - ray.origin.y) * inv;
        float ns = -1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2, t2 = tmp, ns = 1.0f; }
        if (t1 > tmin) tmin = t1, hit_n = (ck_v2){0.0f, ns};
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return h;
    }
    h.hit = true;
    h.t = tmin;
    h.point = ck_v2_add(ray.origin, ck_v2_scale(ray.dir, tmin));
    h.normal = hit_n;
    return h;
}

ck_ray_hit2 ck_ray2_circle(ck_ray2 ray, ck_circle c, float max_t) {
    ck_ray_hit2 h = {0};
    float a = ck_v2_dot(ray.dir, ray.dir);
    if (a <= 1e-12f) return h;
    ck_v2 m = ck_v2_sub(ray.origin, c.center);
    float b = ck_v2_dot(m, ray.dir);
    float cc = ck_v2_dot(m, m) - c.r * c.r;
    if (cc > 0.0f && b > 0.0f) return h;
    float disc = b * b - a * cc;
    if (disc < 0.0f) return h;
    float t = (-b - ck_sqrtf(disc)) / a;
    if (t < 0.0f) t = 0.0f; /* origin inside circle */
    if (max_t > 0.0f && t > max_t) return h;
    h.hit = true;
    h.t = t;
    h.point = ck_v2_add(ray.origin, ck_v2_scale(ray.dir, t));
    h.normal = ck_v2_norm(ck_v2_sub(h.point, c.center));
    return h;
}

ck_ray_hit2 ck_ray2_seg2(ck_ray2 ray, ck_seg2 s, float max_t) {
    ck_ray_hit2 h = {0};
    ck_v2 v1 = ck_v2_sub(ray.origin, s.a);
    ck_v2 v2 = ck_v2_sub(s.b, s.a);
    ck_v2 v3 = {-ray.dir.y, ray.dir.x};
    float dot = ck_v2_dot(v2, v3);
    if (ck_fabsf(dot) <= 1e-12f) return h;
    float inv = 1.0f / dot;
    float t = ck_v2_cross(v2, v1) * inv;
    float u = ck_v2_dot(v1, v3) * inv;
    if (t < 0.0f || u < 0.0f || u > 1.0f) return h;
    if (max_t > 0.0f && t > max_t) return h;
    h.hit = true;
    h.t = t;
    h.point = ck_v2_add(ray.origin, ck_v2_scale(ray.dir, t));
    ck_v2 n = ck_v2_norm(ck_v2_perp(v2));
    if (ck_v2_dot(n, ray.dir) > 0.0f) n = ck_v2_neg(n);
    h.normal = n;
    return h;
}

ck_ray_hit2 ck_sweep_rect(ck_rect moving, ck_v2 delta, ck_rect target) {
    ck_v2 half = ck_v2_scale(ck_rect_size(moving), 0.5f);
    ck_rect expanded = {ck_v2_sub(target.min, half), ck_v2_add(target.max, half)};
    ck_ray2 ray = {ck_rect_mid(moving), delta};
    ck_ray_hit2 h = ck_ray2_rect(ray, expanded, 1.0f);
    if (h.hit && h.t > 1.0f) h.hit = false;
    return h;
}

/* ================================ 2D grid line, DDA raycast & LOS ================================ */

int ck_grid_line(ck_iv2 a, ck_iv2 b, ck_grid_visit_fn visit, void *ctx) {
    int x0 = a.x, y0 = a.y, x1 = b.x, y1 = b.y;
    int dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int dy = y1 > y0 ? y1 - y0 : y0 - y1;
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx - dy;
    int count = 0;
    for (;;) {
        count++;
        if (visit && !visit(x0, y0, ctx)) return count;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err * 2;
        if (e2 > -dy) {
            err -= dy;
            x0 += sx;
        }
        if (e2 < dx) {
            err += dx;
            y0 += sy;
        }
    }
    return count;
}

ck_grid_ray_hit ck_grid_raycast(ck_v2 origin, ck_v2 dir, float max_t, ck_grid_solid_fn is_solid, void *ctx) {
    ck_grid_ray_hit h = {0};
    if (!is_solid || max_t < 0.0f) return h;

    int ix = fast_floori(origin.x);
    int iy = fast_floori(origin.y);
    if (is_solid(ix, iy, ctx)) {
        h.hit = true;
        h.cell = (ck_iv2){ix, iy};
        h.normal = (ck_iv2){0, 0};
        h.t = 0.0f;
        return h;
    }
    if (max_t <= 0.0f || ck_v2_len_sq(dir) <= 1e-12f) return h;

    int step_x = 0, step_y = 0;
    float t_delta_x = 1e30f, t_max_x = 1e30f;
    float t_delta_y = 1e30f, t_max_y = 1e30f;

    if (dir.x > 1e-12f) {
        step_x = 1;
        t_delta_x = 1.0f / dir.x;
        t_max_x = ((float)(ix + 1) - origin.x) * t_delta_x;
    } else if (dir.x < -1e-12f) {
        step_x = -1;
        t_delta_x = -1.0f / dir.x;
        t_max_x = (origin.x - (float)ix) * t_delta_x;
    }

    if (dir.y > 1e-12f) {
        step_y = 1;
        t_delta_y = 1.0f / dir.y;
        t_max_y = ((float)(iy + 1) - origin.y) * t_delta_y;
    } else if (dir.y < -1e-12f) {
        step_y = -1;
        t_delta_y = -1.0f / dir.y;
        t_max_y = (origin.y - (float)iy) * t_delta_y;
    }

    for (;;) {
        if (t_max_x < t_max_y) {
            float t = t_max_x;
            if (t > max_t) break;
            ix += step_x;
            t_max_x += t_delta_x;
            if (is_solid(ix, iy, ctx)) {
                h.hit = true;
                h.cell = (ck_iv2){ix, iy};
                h.normal = (ck_iv2){-step_x, 0};
                h.t = t;
                return h;
            }
        } else if (t_max_y < t_max_x) {
            float t = t_max_y;
            if (t > max_t) break;
            iy += step_y;
            t_max_y += t_delta_y;
            if (is_solid(ix, iy, ctx)) {
                h.hit = true;
                h.cell = (ck_iv2){ix, iy};
                h.normal = (ck_iv2){0, -step_y};
                h.t = t;
                return h;
            }
        } else {
            /* Exact grid corner crossing: test both adjacent cells to prevent diagonal wall-peeking. */
            float t = t_max_x;
            if (t > max_t) break;
            if (step_x != 0 && is_solid(ix + step_x, iy, ctx)) {
                h.hit = true;
                h.cell = (ck_iv2){ix + step_x, iy};
                h.normal = (ck_iv2){-step_x, 0};
                h.t = t;
                return h;
            }
            if (step_y != 0 && is_solid(ix, iy + step_y, ctx)) {
                h.hit = true;
                h.cell = (ck_iv2){ix, iy + step_y};
                h.normal = (ck_iv2){0, -step_y};
                h.t = t;
                return h;
            }
            ix += step_x;
            iy += step_y;
            t_max_x += t_delta_x;
            t_max_y += t_delta_y;
            if (is_solid(ix, iy, ctx)) {
                h.hit = true;
                h.cell = (ck_iv2){ix, iy};
                h.normal = (ck_iv2){-step_x, -step_y};
                h.t = t;
                return h;
            }
        }
    }
    return h;
}

bool ck_grid_los(ck_iv2 a, ck_iv2 b, ck_grid_solid_fn is_solid, void *ctx) {
    if (!is_solid) return true;
    if (is_solid(a.x, a.y, ctx)) return false;
    if (ck_iv2_eq(a, b)) return true;
    if (is_solid(b.x, b.y, ctx)) return false;

    int x = a.x, y = a.y;
    int64_t dx = b.x > a.x ? (int64_t)b.x - a.x : (int64_t)a.x - b.x;
    int64_t dy = b.y > a.y ? (int64_t)b.y - a.y : (int64_t)a.y - b.y;
    int sx = b.x > a.x ? 1 : -1;
    int sy = b.y > a.y ? 1 : -1;

    if (dx == 0) {
        while (y != b.y) {
            y += sy;
            if (is_solid(x, y, ctx)) return false;
        }
        return true;
    }
    if (dy == 0) {
        while (x != b.x) {
            x += sx;
            if (is_solid(x, y, ctx)) return false;
        }
        return true;
    }

    int64_t tx = dy, ty = dx;
    int64_t dtx = dy * 2, dty = dx * 2;
    while (x != b.x || y != b.y) {
        if (tx < ty) {
            x += sx;
            tx += dtx;
            if (is_solid(x, y, ctx)) return false;
        } else if (ty < tx) {
            y += sy;
            ty += dty;
            if (is_solid(x, y, ctx)) return false;
        } else {
            /* Exact corner crossing: both adjacent orthogonal cells must be clear. */
            if (is_solid(x + sx, y, ctx) || is_solid(x, y + sy, ctx)) return false;
            x += sx;
            y += sy;
            tx += dtx;
            ty += dty;
            if (is_solid(x, y, ctx)) return false;
        }
    }
    return true;
}

/* ================================ 3D collision ================================ */

bool ck_overlaps_sphere_box(ck_sphere s, ck_box b) {
    ck_v3 closest = ck_v3_clamp(s.center, b.min, b.max);
    return ck_v3_dist_sq(s.center, closest) <= s.r * s.r;
}

ck_hit3 ck_col_box_box(ck_box a, ck_box b) {
    ck_hit3 h = {0};
    float ox1 = b.max.x - a.min.x, ox2 = a.max.x - b.min.x;
    if (ox1 <= 0.0f || ox2 <= 0.0f) return h;
    float oy1 = b.max.y - a.min.y, oy2 = a.max.y - b.min.y;
    if (oy1 <= 0.0f || oy2 <= 0.0f) return h;
    float oz1 = b.max.z - a.min.z, oz2 = a.max.z - b.min.z;
    if (oz1 <= 0.0f || oz2 <= 0.0f) return h;

    float ox = ox1 < ox2 ? ox1 : ox2;
    float oy = oy1 < oy2 ? oy1 : oy2;
    float oz = oz1 < oz2 ? oz1 : oz2;
    h.hit = true;
    ck_v3 mid = {
        (ck_fmaxf(a.min.x, b.min.x) + ck_fminf(a.max.x, b.max.x)) * 0.5f,
        (ck_fmaxf(a.min.y, b.min.y) + ck_fminf(a.max.y, b.max.y)) * 0.5f,
        (ck_fmaxf(a.min.z, b.min.z) + ck_fminf(a.max.z, b.max.z)) * 0.5f,
    };
    if (ox <= oy && ox <= oz) {
        h.depth = ox;
        h.normal = ox1 < ox2 ? (ck_v3){1, 0, 0} : (ck_v3){-1, 0, 0};
        mid.x = ox1 < ox2 ? a.min.x : a.max.x;
    } else if (oy <= oz) {
        h.depth = oy;
        h.normal = oy1 < oy2 ? (ck_v3){0, 1, 0} : (ck_v3){0, -1, 0};
        mid.y = oy1 < oy2 ? a.min.y : a.max.y;
    } else {
        h.depth = oz;
        h.normal = oz1 < oz2 ? (ck_v3){0, 0, 1} : (ck_v3){0, 0, -1};
        mid.z = oz1 < oz2 ? a.min.z : a.max.z;
    }
    h.point = mid;
    return h;
}

ck_hit3 ck_col_sphere_sphere(ck_sphere a, ck_sphere b) {
    ck_hit3 h = {0};
    ck_v3 d = ck_v3_sub(a.center, b.center);
    float dist_sq = ck_v3_len_sq(d);
    float rr = a.r + b.r;
    if (dist_sq >= rr * rr) return h;
    h.hit = true;
    if (dist_sq <= 1e-12f) {
        h.normal = (ck_v3){0, 1, 0};
        h.depth = rr;
        h.point = a.center;
        return h;
    }
    float dist = ck_sqrtf(dist_sq);
    h.normal = ck_v3_scale(d, 1.0f / dist);
    h.depth = rr - dist;
    h.point = ck_v3_add(b.center, ck_v3_scale(h.normal, b.r));
    return h;
}

ck_hit3 ck_col_sphere_box(ck_sphere s, ck_box b) {
    ck_hit3 h = {0};
    ck_v3 closest = ck_v3_clamp(s.center, b.min, b.max);
    ck_v3 d = ck_v3_sub(s.center, closest);
    float dist_sq = ck_v3_len_sq(d);
    if (dist_sq >= s.r * s.r) return h;
    h.hit = true;
    if (dist_sq > 1e-12f) {
        float dist = ck_sqrtf(dist_sq);
        h.normal = ck_v3_scale(d, 1.0f / dist);
        h.depth = s.r - dist;
        h.point = closest;
        return h;
    }
    float faces[6] = {
        s.center.x - b.min.x, b.max.x - s.center.x, s.center.y - b.min.y,
        b.max.y - s.center.y, s.center.z - b.min.z, b.max.z - s.center.z,
    };
    static const ck_v3 normals[6] = {{-1, 0, 0}, {1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}, {0, 0, 1}};
    int best = 0;
    for (int i = 1; i < 6; i++)
        if (faces[i] < faces[best]) best = i;
    h.normal = normals[best];
    h.depth = faces[best] + s.r;
    h.point = ck_v3_add(s.center, ck_v3_scale(h.normal, faces[best]));
    return h;
}

static void closest_seg3_seg3(ck_v3 p1, ck_v3 q1, ck_v3 p2, ck_v3 q2, ck_v3 *c1, ck_v3 *c2) {
    ck_v3 d1 = ck_v3_sub(q1, p1), d2 = ck_v3_sub(q2, p2), r = ck_v3_sub(p1, p2);
    float a = ck_v3_dot(d1, d1), e = ck_v3_dot(d2, d2), f = ck_v3_dot(d2, r);
    float s = 0.0f, t = 0.0f;
    if (a <= 1e-12f && e <= 1e-12f) {
        *c1 = p1, *c2 = p2;
        return;
    }
    if (a <= 1e-12f) {
        t = ck_clamp01f(f / e);
    } else {
        float c = ck_v3_dot(d1, r);
        if (e <= 1e-12f) {
            s = ck_clamp01f(-c / a);
        } else {
            float b = ck_v3_dot(d1, d2);
            float denom = a * e - b * b;
            s = denom != 0.0f ? ck_clamp01f((b * f - c * e) / denom) : 0.0f;
            t = (b * s + f) / e;
            if (t < 0.0f) {
                t = 0.0f;
                s = ck_clamp01f(-c / a);
            } else if (t > 1.0f) {
                t = 1.0f;
                s = ck_clamp01f((b - c) / a);
            }
        }
    }
    *c1 = ck_v3_add(p1, ck_v3_scale(d1, s));
    *c2 = ck_v3_add(p2, ck_v3_scale(d2, t));
}

ck_hit3 ck_col_capsule3_capsule3(ck_capsule3 a, ck_capsule3 b) {
    ck_v3 c1, c2;
    closest_seg3_seg3(a.a, a.b, b.a, b.b, &c1, &c2);
    return ck_col_sphere_sphere((ck_sphere){c1, a.r}, (ck_sphere){c2, b.r});
}

ck_ray_hit3 ck_ray3_box(ck_ray3 ray, ck_box b, float max_t) {
    ck_ray_hit3 h = {0};
    float tmin = 0.0f, tmax = max_t > 0.0f ? max_t : 1e30f;
    ck_v3 hit_n = {0, 0, 0};

    if (ck_fabsf(ray.dir.x) <= 1e-12f) {
        if (ray.origin.x < b.min.x || ray.origin.x > b.max.x) return h;
    } else {
        float inv = 1.0f / ray.dir.x;
        float t1 = (b.min.x - ray.origin.x) * inv, t2 = (b.max.x - ray.origin.x) * inv;
        float ns = -1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2, t2 = tmp, ns = 1.0f; }
        if (t1 > tmin) tmin = t1, hit_n = (ck_v3){ns, 0.0f, 0.0f};
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return h;
    }
    if (ck_fabsf(ray.dir.y) <= 1e-12f) {
        if (ray.origin.y < b.min.y || ray.origin.y > b.max.y) return h;
    } else {
        float inv = 1.0f / ray.dir.y;
        float t1 = (b.min.y - ray.origin.y) * inv, t2 = (b.max.y - ray.origin.y) * inv;
        float ns = -1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2, t2 = tmp, ns = 1.0f; }
        if (t1 > tmin) tmin = t1, hit_n = (ck_v3){0.0f, ns, 0.0f};
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return h;
    }
    if (ck_fabsf(ray.dir.z) <= 1e-12f) {
        if (ray.origin.z < b.min.z || ray.origin.z > b.max.z) return h;
    } else {
        float inv = 1.0f / ray.dir.z;
        float t1 = (b.min.z - ray.origin.z) * inv, t2 = (b.max.z - ray.origin.z) * inv;
        float ns = -1.0f;
        if (t1 > t2) { float tmp = t1; t1 = t2, t2 = tmp, ns = 1.0f; }
        if (t1 > tmin) tmin = t1, hit_n = (ck_v3){0.0f, 0.0f, ns};
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return h;
    }
    h.hit = true;
    h.t = tmin;
    h.point = ck_v3_add(ray.origin, ck_v3_scale(ray.dir, tmin));
    h.normal = hit_n;
    return h;
}

ck_ray_hit3 ck_ray3_sphere(ck_ray3 ray, ck_sphere s, float max_t) {
    ck_ray_hit3 h = {0};
    float a = ck_v3_dot(ray.dir, ray.dir);
    if (a <= 1e-12f) return h;
    ck_v3 m = ck_v3_sub(ray.origin, s.center);
    float b = ck_v3_dot(m, ray.dir);
    float cc = ck_v3_dot(m, m) - s.r * s.r;
    if (cc > 0.0f && b > 0.0f) return h;
    float disc = b * b - a * cc;
    if (disc < 0.0f) return h;
    float t = (-b - ck_sqrtf(disc)) / a;
    if (t < 0.0f) t = 0.0f;
    if (max_t > 0.0f && t > max_t) return h;
    h.hit = true;
    h.t = t;
    h.point = ck_v3_add(ray.origin, ck_v3_scale(ray.dir, t));
    h.normal = ck_v3_norm(ck_v3_sub(h.point, s.center));
    return h;
}

ck_ray_hit3 ck_ray3_plane(ck_ray3 ray, ck_plane pl, float max_t) {
    ck_ray_hit3 h = {0};
    float denom = ck_v3_dot(pl.normal, ray.dir);
    if (ck_fabsf(denom) <= 1e-12f) return h;
    float t = (pl.d - ck_v3_dot(pl.normal, ray.origin)) / denom;
    if (t < 0.0f || (max_t > 0.0f && t > max_t)) return h;
    h.hit = true;
    h.t = t;
    h.point = ck_v3_add(ray.origin, ck_v3_scale(ray.dir, t));
    h.normal = denom < 0.0f ? pl.normal : ck_v3_neg(pl.normal);
    return h;
}

/* ================================ 2D spatial hash grid ================================ */

static size_t cell_hash(int32_t cx, int32_t cy, size_t mask) {
    uint32_t h = (uint32_t)cx * 73856093u ^ (uint32_t)cy * 19349663u;
    h ^= h >> 16;
    return (size_t)(h & mask);
}

static void spatial_rehash(ck_spatial *s, size_t new_cap) {
    new_cap = (size_t)ck_next_pow2(new_cap < 64 ? 64 : new_cap);
    free(s->buckets);
    s->buckets = ck_alloc(new_cap * sizeof *s->buckets);
    s->bucket_cap = new_cap;
    memset(s->buckets, -1, new_cap * sizeof *s->buckets);
    size_t mask = new_cap - 1;
    for (size_t i = 0; i < s->entry_n; i++) {
        size_t b = cell_hash(s->entries[i].cx, s->entries[i].cy, mask);
        s->entries[i].next = s->buckets[b];
        s->buckets[b] = (int32_t)i;
    }
}

void ck_spatial_init(ck_spatial *s, float cell_size) {
    memset(s, 0, sizeof *s);
    s->cell_size = cell_size > 0.0f ? cell_size : 64.0f;
    s->inv_cell = 1.0f / s->cell_size;
}

void ck_spatial_reserve(ck_spatial *s, size_t expected_entries) {
    if (s->cell_size <= 0.0f) ck_spatial_init(s, 64.0f);
    if (expected_entries > s->entry_cap) {
        s->entries = ck_realloc(s->entries, expected_entries * sizeof *s->entries);
        s->entry_cap = expected_entries;
    }
    if (expected_entries * 2 > s->bucket_cap) spatial_rehash(s, expected_entries * 2);
}

void ck_spatial_clear(ck_spatial *s) {
    s->entry_n = 0;
    if (s->buckets && s->bucket_cap) memset(s->buckets, -1, s->bucket_cap * sizeof *s->buckets);
}

void ck_spatial_free(ck_spatial *s) {
    free(s->buckets);
    free(s->entries);
    free(s->seen_id);
    free(s->seen_gen);
    memset(s, 0, sizeof *s);
}

void ck_spatial_insert(ck_spatial *s, uint32_t id, ck_rect bounds) {
    if (s->cell_size <= 0.0f) ck_spatial_init(s, 64.0f);
    float inv = s->inv_cell;
    int32_t x0 = fast_floori(bounds.min.x * inv);
    int32_t y0 = fast_floori(bounds.min.y * inv);
    int32_t x1 = fast_floori(bounds.max.x * inv);
    int32_t y1 = fast_floori(bounds.max.y * inv);
    if (x1 < x0) x1 = x0;
    if (y1 < y0) y1 = y0;

    if (x0 == x1 && y0 == y1) {
        if (s->entry_n == s->entry_cap) {
            size_t cap = s->entry_cap ? s->entry_cap * 2 : 64;
            s->entries = ck_realloc(s->entries, cap * sizeof *s->entries);
            s->entry_cap = cap;
        }
        if (!s->bucket_cap || (s->entry_n + 1) * 2 > s->bucket_cap) spatial_rehash(s, (s->entry_n + 1) * 2);
        size_t idx = s->entry_n++;
        size_t b = cell_hash(x0, y0, s->bucket_cap - 1);
        s->entries[idx] = (ck_spatial_entry_){x0, y0, id, s->buckets[b], 0};
        s->buckets[b] = (int32_t)idx;
        return;
    }

    size_t add = (size_t)(x1 - x0 + 1) * (size_t)(y1 - y0 + 1);
    if (s->entry_n + add > s->entry_cap) {
        size_t cap = s->entry_cap ? s->entry_cap * 2 : 64;
        while (cap < s->entry_n + add) cap *= 2;
        s->entries = ck_realloc(s->entries, cap * sizeof *s->entries);
        s->entry_cap = cap;
    }
    if (!s->bucket_cap || (s->entry_n + add) * 2 > s->bucket_cap) spatial_rehash(s, (s->entry_n + add) * 2);

    size_t mask = s->bucket_cap - 1;
    int32_t *buckets = s->buckets;
    ck_spatial_entry_ *entries = s->entries;
    size_t idx = s->entry_n;
    uint32_t hx0 = (uint32_t)x0 * 73856093u;
    uint32_t hy = (uint32_t)y0 * 19349663u;
    for (int32_t cy = y0; cy <= y1; cy++, hy += 19349663u) {
        uint32_t hx = hx0;
        for (int32_t cx = x0; cx <= x1; cx++, hx += 73856093u) {
            uint32_t h = hx ^ hy;
            size_t b = (size_t)((h ^ (h >> 16)) & mask);
            entries[idx] = (ck_spatial_entry_){cx, cy, id, buckets[b], 1};
            buckets[b] = (int32_t)idx;
            idx++;
        }
    }
    s->entry_n = idx;
}

static bool spatial_mark_seen(ck_spatial *s, uint32_t id, size_t count_so_far) {
    if (!s->seen_cap || (count_so_far + 1) * 2 >= s->seen_cap) {
        size_t new_cap = s->seen_cap ? s->seen_cap * 2 : 128;
        uint32_t *new_id = ck_alloc(new_cap * sizeof *new_id);
        uint32_t *new_gen = ck_calloc(new_cap, sizeof *new_gen);
        size_t mask = new_cap - 1;
        for (size_t i = 0; i < s->seen_cap; i++) {
            if (s->seen_gen[i] == s->query_gen) {
                uint32_t k = s->seen_id[i];
                size_t slot = (size_t)((k * 2654435761u) & mask);
                while (new_gen[slot] == s->query_gen) slot = (slot + 1) & mask;
                new_id[slot] = k;
                new_gen[slot] = s->query_gen;
            }
        }
        free(s->seen_id);
        free(s->seen_gen);
        s->seen_id = new_id;
        s->seen_gen = new_gen;
        s->seen_cap = new_cap;
    }
    size_t mask = s->seen_cap - 1;
    size_t slot = (size_t)((id * 2654435761u) & mask);
    while (s->seen_gen[slot] == s->query_gen) {
        if (s->seen_id[slot] == id) return false;
        slot = (slot + 1) & mask;
    }
    s->seen_id[slot] = id;
    s->seen_gen[slot] = s->query_gen;
    return true;
}

size_t ck_spatial_query(ck_spatial *s, ck_rect area, uint32_t *out_ids, size_t max_ids) {
    if (!s->bucket_cap || !s->entry_n || !max_ids) return 0;
    float inv = s->inv_cell;
    int32_t x0 = fast_floori(area.min.x * inv);
    int32_t y0 = fast_floori(area.min.y * inv);
    int32_t x1 = fast_floori(area.max.x * inv);
    int32_t y1 = fast_floori(area.max.y * inv);
    size_t mask = s->bucket_cap - 1;
    const int32_t *buckets = s->buckets;
    const ck_spatial_entry_ *entries = s->entries;
    size_t n = 0;

    if (x0 == x1 && y0 == y1) {
        for (int32_t idx = buckets[cell_hash(x0, y0, mask)]; idx >= 0; idx = entries[idx].next) {
            const ck_spatial_entry_ *e = &entries[idx];
            if (e->cx != x0 || e->cy != y0) continue;
            out_ids[n++] = e->id;
            if (n == max_ids) return n;
        }
        return n;
    }

    s->query_gen++;
    if (s->query_gen == 0) {
        if (s->seen_gen) memset(s->seen_gen, 0, s->seen_cap * sizeof *s->seen_gen);
        s->query_gen = 1;
    }
    size_t seen_n = 0;
    uint32_t hx0 = (uint32_t)x0 * 73856093u;
    uint32_t hy = (uint32_t)y0 * 19349663u;
    for (int32_t cy = y0; cy <= y1; cy++, hy += 19349663u) {
        uint32_t hx = hx0;
        for (int32_t cx = x0; cx <= x1; cx++, hx += 73856093u) {
            uint32_t h = hx ^ hy;
            for (int32_t idx = buckets[(size_t)((h ^ (h >> 16)) & mask)]; idx >= 0; idx = entries[idx].next) {
                const ck_spatial_entry_ *e = &entries[idx];
                if (e->cx != cx || e->cy != cy) continue;
                /* Single-cell entities can never appear twice — skip dedup hash completely. */
                if (!e->multi) {
                    out_ids[n++] = e->id;
                    if (n == max_ids) return n;
                } else if (spatial_mark_seen(s, e->id, seen_n)) {
                    seen_n++;
                    out_ids[n++] = e->id;
                    if (n == max_ids) return n;
                }
            }
        }
    }
    return n;
}
