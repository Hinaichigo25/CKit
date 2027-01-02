/* ckg_math.h - 2D/3D vectors, integer grid coordinates, 4x4 matrices, quaternions and colors.
   Part of ckit::game. Pure C23, renderer-agnostic, built on ckmath.h.

   Conventions:
     - Matrices (ck_m4) are column-major: m[col * 4 + row], ready for OpenGL / Vulkan / Metal without transposing.
     - 3D space is right-handed (+X right, +Y up, -Z forward).
     - Projections come in two depth ranges: _no for [-1, 1] (OpenGL) and _zo for [0, 1] (Vulkan / Metal / D3D12).
     - Normalizing a zero-length vector safely returns {0}. */
#ifndef CKIT_CKG_MATH_H
#define CKIT_CKG_MATH_H

#include "base.h"
#include "ckmath.h"

/* ================================ 2D float vector ================================ */

typedef struct {
    float x, y;
} ck_v2;

static inline ck_v2 ck_v2_make(float x, float y) { return (ck_v2){x, y}; }
static inline ck_v2 ck_v2_splat(float s) { return (ck_v2){s, s}; }
static inline ck_v2 ck_v2_add(ck_v2 a, ck_v2 b) { return (ck_v2){a.x + b.x, a.y + b.y}; }
static inline ck_v2 ck_v2_sub(ck_v2 a, ck_v2 b) { return (ck_v2){a.x - b.x, a.y - b.y}; }
static inline ck_v2 ck_v2_mul(ck_v2 a, ck_v2 b) { return (ck_v2){a.x * b.x, a.y * b.y}; }
static inline ck_v2 ck_v2_scale(ck_v2 v, float s) { return (ck_v2){v.x * s, v.y * s}; }
static inline ck_v2 ck_v2_neg(ck_v2 v) { return (ck_v2){-v.x, -v.y}; }
static inline float ck_v2_dot(ck_v2 a, ck_v2 b) { return a.x * b.x + a.y * b.y; }
static inline float ck_v2_cross(ck_v2 a, ck_v2 b) { return a.x * b.y - a.y * b.x; }
static inline float ck_v2_len_sq(ck_v2 v) { return v.x * v.x + v.y * v.y; }
static inline float ck_v2_len(ck_v2 v) { return ck_sqrtf(v.x * v.x + v.y * v.y); }
static inline float ck_v2_dist_sq(ck_v2 a, ck_v2 b) { return ck_v2_len_sq(ck_v2_sub(a, b)); }
static inline float ck_v2_dist(ck_v2 a, ck_v2 b) { return ck_v2_len(ck_v2_sub(a, b)); }
static inline ck_v2 ck_v2_norm(ck_v2 v) {
    float l2 = ck_v2_len_sq(v);
    if (l2 <= 0.0f) return (ck_v2){0, 0};
    float inv = 1.0f / ck_sqrtf(l2);
    return (ck_v2){v.x * inv, v.y * inv};
}
static inline ck_v2 ck_v2_perp(ck_v2 v) { return (ck_v2){-v.y, v.x}; }
static inline ck_v2 ck_v2_min(ck_v2 a, ck_v2 b) { return (ck_v2){ck_fminf(a.x, b.x), ck_fminf(a.y, b.y)}; }
static inline ck_v2 ck_v2_max(ck_v2 a, ck_v2 b) { return (ck_v2){ck_fmaxf(a.x, b.x), ck_fmaxf(a.y, b.y)}; }
static inline ck_v2 ck_v2_abs(ck_v2 v) { return (ck_v2){ck_fabsf(v.x), ck_fabsf(v.y)}; }
static inline ck_v2 ck_v2_clamp(ck_v2 v, ck_v2 lo, ck_v2 hi) {
    return (ck_v2){ck_clampf(v.x, lo.x, hi.x), ck_clampf(v.y, lo.y, hi.y)};
}
static inline ck_v2 ck_v2_clamp_len(ck_v2 v, float max_len) {
    if (max_len <= 0.0f) return (ck_v2){0, 0};
    float l2 = ck_v2_len_sq(v);
    if (l2 <= max_len * max_len) return v;
    return ck_v2_scale(v, max_len / ck_sqrtf(l2));
}
static inline ck_v2 ck_v2_lerp(ck_v2 a, ck_v2 b, float t) { return (ck_v2){ck_lerpf(a.x, b.x, t), ck_lerpf(a.y, b.y, t)}; }
static inline ck_v2 ck_v2_damp(ck_v2 a, ck_v2 b, float half, float dt) {
    return (ck_v2){ck_dampf(a.x, b.x, half, dt), ck_dampf(a.y, b.y, half, dt)};
}
static inline ck_v2 ck_v2_move_towards(ck_v2 a, ck_v2 b, float max_delta) {
    ck_v2 d = ck_v2_sub(b, a);
    float l2 = ck_v2_len_sq(d);
    if (max_delta <= 0.0f || l2 == 0.0f) return a;
    if (l2 <= max_delta * max_delta) return b;
    return ck_v2_add(a, ck_v2_scale(d, max_delta / ck_sqrtf(l2)));
}
static inline ck_v2 ck_v2_reflect(ck_v2 v, ck_v2 normal) { return ck_v2_sub(v, ck_v2_scale(normal, 2.0f * ck_v2_dot(v, normal))); }
static inline ck_v2 ck_v2_project(ck_v2 v, ck_v2 onto) {
    float l2 = ck_v2_len_sq(onto);
    return l2 > 0.0f ? ck_v2_scale(onto, ck_v2_dot(v, onto) / l2) : (ck_v2){0, 0};
}
static inline ck_v2 ck_v2_rotate(ck_v2 v, float rad) {
    float s, c;
    ck_sincosf(rad, &s, &c);
    return (ck_v2){v.x * c - v.y * s, v.x * s + v.y * c};
}
static inline float ck_v2_angle(ck_v2 v) { return ck_atan2f(v.y, v.x); }
static inline ck_v2 ck_v2_from_angle(float rad) {
    float s, c;
    ck_sincosf(rad, &s, &c);
    return (ck_v2){c, s};
}
static inline bool ck_v2_near(ck_v2 a, ck_v2 b, float eps) {
    return ck_fabsf(a.x - b.x) <= eps && ck_fabsf(a.y - b.y) <= eps;
}

/* ================================ 3D float vector ================================ */

typedef struct {
    float x, y, z;
} ck_v3;

static inline ck_v3 ck_v3_make(float x, float y, float z) { return (ck_v3){x, y, z}; }
static inline ck_v3 ck_v3_splat(float s) { return (ck_v3){s, s, s}; }
static inline ck_v3 ck_v3_add(ck_v3 a, ck_v3 b) { return (ck_v3){a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline ck_v3 ck_v3_sub(ck_v3 a, ck_v3 b) { return (ck_v3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline ck_v3 ck_v3_mul(ck_v3 a, ck_v3 b) { return (ck_v3){a.x * b.x, a.y * b.y, a.z * b.z}; }
static inline ck_v3 ck_v3_scale(ck_v3 v, float s) { return (ck_v3){v.x * s, v.y * s, v.z * s}; }
static inline ck_v3 ck_v3_neg(ck_v3 v) { return (ck_v3){-v.x, -v.y, -v.z}; }
static inline float ck_v3_dot(ck_v3 a, ck_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline ck_v3 ck_v3_cross(ck_v3 a, ck_v3 b) {
    return (ck_v3){a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
static inline float ck_v3_len_sq(ck_v3 v) { return v.x * v.x + v.y * v.y + v.z * v.z; }
static inline float ck_v3_len(ck_v3 v) { return ck_sqrtf(v.x * v.x + v.y * v.y + v.z * v.z); }
static inline float ck_v3_dist_sq(ck_v3 a, ck_v3 b) { return ck_v3_len_sq(ck_v3_sub(a, b)); }
static inline float ck_v3_dist(ck_v3 a, ck_v3 b) { return ck_v3_len(ck_v3_sub(a, b)); }
static inline ck_v3 ck_v3_norm(ck_v3 v) {
    float l2 = ck_v3_len_sq(v);
    if (l2 <= 0.0f) return (ck_v3){0, 0, 0};
    float inv = 1.0f / ck_sqrtf(l2);
    return (ck_v3){v.x * inv, v.y * inv, v.z * inv};
}
static inline ck_v3 ck_v3_min(ck_v3 a, ck_v3 b) {
    return (ck_v3){ck_fminf(a.x, b.x), ck_fminf(a.y, b.y), ck_fminf(a.z, b.z)};
}
static inline ck_v3 ck_v3_max(ck_v3 a, ck_v3 b) {
    return (ck_v3){ck_fmaxf(a.x, b.x), ck_fmaxf(a.y, b.y), ck_fmaxf(a.z, b.z)};
}
static inline ck_v3 ck_v3_abs(ck_v3 v) { return (ck_v3){ck_fabsf(v.x), ck_fabsf(v.y), ck_fabsf(v.z)}; }
static inline ck_v3 ck_v3_clamp(ck_v3 v, ck_v3 lo, ck_v3 hi) {
    return (ck_v3){ck_clampf(v.x, lo.x, hi.x), ck_clampf(v.y, lo.y, hi.y), ck_clampf(v.z, lo.z, hi.z)};
}
static inline ck_v3 ck_v3_clamp_len(ck_v3 v, float max_len) {
    if (max_len <= 0.0f) return (ck_v3){0, 0, 0};
    float l2 = ck_v3_len_sq(v);
    if (l2 <= max_len * max_len) return v;
    return ck_v3_scale(v, max_len / ck_sqrtf(l2));
}
static inline ck_v3 ck_v3_lerp(ck_v3 a, ck_v3 b, float t) {
    return (ck_v3){ck_lerpf(a.x, b.x, t), ck_lerpf(a.y, b.y, t), ck_lerpf(a.z, b.z, t)};
}
static inline ck_v3 ck_v3_damp(ck_v3 a, ck_v3 b, float half, float dt) {
    return (ck_v3){ck_dampf(a.x, b.x, half, dt), ck_dampf(a.y, b.y, half, dt), ck_dampf(a.z, b.z, half, dt)};
}
static inline ck_v3 ck_v3_move_towards(ck_v3 a, ck_v3 b, float max_delta) {
    ck_v3 d = ck_v3_sub(b, a);
    float l2 = ck_v3_len_sq(d);
    if (max_delta <= 0.0f || l2 == 0.0f) return a;
    if (l2 <= max_delta * max_delta) return b;
    return ck_v3_add(a, ck_v3_scale(d, max_delta / ck_sqrtf(l2)));
}
static inline ck_v3 ck_v3_reflect(ck_v3 v, ck_v3 normal) { return ck_v3_sub(v, ck_v3_scale(normal, 2.0f * ck_v3_dot(v, normal))); }
static inline ck_v3 ck_v3_project(ck_v3 v, ck_v3 onto) {
    float l2 = ck_v3_len_sq(onto);
    return l2 > 0.0f ? ck_v3_scale(onto, ck_v3_dot(v, onto) / l2) : (ck_v3){0, 0, 0};
}
static inline bool ck_v3_near(ck_v3 a, ck_v3 b, float eps) {
    return ck_fabsf(a.x - b.x) <= eps && ck_fabsf(a.y - b.y) <= eps && ck_fabsf(a.z - b.z) <= eps;
}

/* ================================ 4D float vector ================================ */

typedef struct {
    float x, y, z, w;
} ck_v4;

static inline ck_v4 ck_v4_make(float x, float y, float z, float w) { return (ck_v4){x, y, z, w}; }
static inline ck_v4 ck_v4_from_v3(ck_v3 v, float w) { return (ck_v4){v.x, v.y, v.z, w}; }
static inline ck_v3 ck_v4_xyz(ck_v4 v) { return (ck_v3){v.x, v.y, v.z}; }
static inline ck_v4 ck_v4_add(ck_v4 a, ck_v4 b) { return (ck_v4){a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
static inline ck_v4 ck_v4_sub(ck_v4 a, ck_v4 b) { return (ck_v4){a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
static inline ck_v4 ck_v4_scale(ck_v4 v, float s) { return (ck_v4){v.x * s, v.y * s, v.z * s, v.w * s}; }
static inline float ck_v4_dot(ck_v4 a, ck_v4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
static inline ck_v4 ck_v4_lerp(ck_v4 a, ck_v4 b, float t) {
    return (ck_v4){ck_lerpf(a.x, b.x, t), ck_lerpf(a.y, b.y, t), ck_lerpf(a.z, b.z, t), ck_lerpf(a.w, b.w, t)};
}
static inline bool ck_v4_near(ck_v4 a, ck_v4 b, float eps) {
    return ck_fabsf(a.x - b.x) <= eps && ck_fabsf(a.y - b.y) <= eps && ck_fabsf(a.z - b.z) <= eps && ck_fabsf(a.w - b.w) <= eps;
}

/* ================================ integer grid vectors ================================ */

typedef struct {
    int32_t x, y;
} ck_iv2;

typedef struct {
    int32_t x, y, z;
} ck_iv3;

static inline ck_iv2 ck_iv2_make(int32_t x, int32_t y) { return (ck_iv2){x, y}; }
static inline ck_iv2 ck_iv2_add(ck_iv2 a, ck_iv2 b) { return (ck_iv2){a.x + b.x, a.y + b.y}; }
static inline ck_iv2 ck_iv2_sub(ck_iv2 a, ck_iv2 b) { return (ck_iv2){a.x - b.x, a.y - b.y}; }
static inline bool ck_iv2_eq(ck_iv2 a, ck_iv2 b) { return a.x == b.x && a.y == b.y; }
static inline int32_t ck_iv2_manhattan(ck_iv2 a, ck_iv2 b) {
    int32_t dx = a.x - b.x, dy = a.y - b.y;
    return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
}
static inline int32_t ck_iv2_chebyshev(ck_iv2 a, ck_iv2 b) {
    int32_t dx = a.x - b.x, dy = a.y - b.y;
    if (dx < 0) dx = -dx;
    if (dy < 0) dy = -dy;
    return dx > dy ? dx : dy;
}
static inline ck_v2 ck_iv2_to_v2(ck_iv2 v) { return (ck_v2){(float)v.x, (float)v.y}; }
static inline ck_iv2 ck_iv2_from_v2(ck_v2 v) { return (ck_iv2){(int32_t)ck_floorf(v.x), (int32_t)ck_floorf(v.y)}; }

static inline ck_iv3 ck_iv3_make(int32_t x, int32_t y, int32_t z) { return (ck_iv3){x, y, z}; }
static inline ck_iv3 ck_iv3_add(ck_iv3 a, ck_iv3 b) { return (ck_iv3){a.x + b.x, a.y + b.y, a.z + b.z}; }
static inline ck_iv3 ck_iv3_sub(ck_iv3 a, ck_iv3 b) { return (ck_iv3){a.x - b.x, a.y - b.y, a.z - b.z}; }
static inline bool ck_iv3_eq(ck_iv3 a, ck_iv3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
static inline int32_t ck_iv3_manhattan(ck_iv3 a, ck_iv3 b) {
    int32_t dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy) + (dz < 0 ? -dz : dz);
}
static inline ck_v3 ck_iv3_to_v3(ck_iv3 v) { return (ck_v3){(float)v.x, (float)v.y, (float)v.z}; }
static inline ck_iv3 ck_iv3_from_v3(ck_v3 v) {
    return (ck_iv3){(int32_t)ck_floorf(v.x), (int32_t)ck_floorf(v.y), (int32_t)ck_floorf(v.z)};
}

/* ================================ quaternion ================================ */

typedef struct {
    float x, y, z, w;
} ck_quat;

static inline ck_quat ck_quat_id(void) { return (ck_quat){0.0f, 0.0f, 0.0f, 1.0f}; }
ck_quat ck_quat_from_axis_angle(ck_v3 axis, float rad);
/* Intrinsic YXZ (yaw around Y, then pitch around X, then roll around Z) — standard game camera/object Euler order. */
ck_quat ck_quat_from_euler(float pitch, float yaw, float roll);
ck_v3 ck_quat_to_euler(ck_quat q); /* returns {pitch, yaw, roll} in radians */
ck_quat ck_quat_mul(ck_quat a, ck_quat b);
static inline ck_quat ck_quat_conj(ck_quat q) { return (ck_quat){-q.x, -q.y, -q.z, q.w}; }
ck_quat ck_quat_norm(ck_quat q);
ck_v3 ck_quat_rotate_v3(ck_quat q, ck_v3 v);
ck_quat ck_quat_nlerp(ck_quat a, ck_quat b, float t);
ck_quat ck_quat_slerp(ck_quat a, ck_quat b, float t);

/* ================================ 4x4 matrix (column-major) ================================ */

typedef struct {
    float m[16]; /* column c, row r is m[c * 4 + r] */
} ck_m4;

ck_m4 ck_m4_id(void);
ck_m4 ck_m4_mul(ck_m4 a, ck_m4 b);
ck_v4 ck_m4_mul_v4(ck_m4 m, ck_v4 v);
ck_v3 ck_m4_mul_point(ck_m4 m, ck_v3 p); /* w = 1, divides by w' if nonzero */
ck_v3 ck_m4_mul_dir(ck_m4 m, ck_v3 d);   /* w = 0, ignores translation */
ck_m4 ck_m4_translate(ck_v3 t);
ck_m4 ck_m4_scale(ck_v3 s);
ck_m4 ck_m4_rotate_x(float rad);
ck_m4 ck_m4_rotate_y(float rad);
ck_m4 ck_m4_rotate_z(float rad);
ck_m4 ck_m4_rotate_axis(ck_v3 axis, float rad);
ck_m4 ck_m4_from_quat(ck_quat q);
ck_quat ck_quat_from_m4(ck_m4 m);
ck_m4 ck_m4_trs(ck_v3 pos, ck_quat rot, ck_v3 scale);
ck_m4 ck_m4_transpose(ck_m4 m);
/* Full 4x4 inverse. If singular, returns identity and sets *ok = false (if ok != NULL). */
ck_m4 ck_m4_inverse(ck_m4 m, bool *ok);

/* Right-handed projections: _no maps Z to [-1, 1] (OpenGL), _zo maps Z to [0, 1] (Vulkan / Metal / D3D12). */
ck_m4 ck_m4_ortho_no(float left, float right, float bottom, float top, float znear, float zfar);
ck_m4 ck_m4_ortho_zo(float left, float right, float bottom, float top, float znear, float zfar);
ck_m4 ck_m4_perspective_no(float fov_y_rad, float aspect, float znear, float zfar);
ck_m4 ck_m4_perspective_zo(float fov_y_rad, float aspect, float znear, float zfar);
ck_m4 ck_m4_look_at(ck_v3 eye, ck_v3 target, ck_v3 up);

/* ================================ color ================================ */

typedef struct {
    float r, g, b, a;
} ck_color;

static inline ck_color ck_color_make(float r, float g, float b, float a) { return (ck_color){r, g, b, a}; }
static inline ck_color ck_color_rgba8(uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    return (ck_color){r * (1.0f / 255.0f), g * (1.0f / 255.0f), b * (1.0f / 255.0f), a * (1.0f / 255.0f)};
}
/* 0xRRGGBBAA <-> ck_color */
static inline ck_color ck_color_from_hex(uint32_t rgba) {
    return ck_color_rgba8((uint8_t)(rgba >> 24), (uint8_t)(rgba >> 16), (uint8_t)(rgba >> 8), (uint8_t)rgba);
}
static inline ck_color ck_color_from_rgb_hex(uint32_t rgb, float a) {
    return (ck_color){((rgb >> 16) & 0xFF) * (1.0f / 255.0f), ((rgb >> 8) & 0xFF) * (1.0f / 255.0f), (rgb & 0xFF) * (1.0f / 255.0f), a};
}
static inline uint32_t ck_color_to_hex(ck_color c) {
    return ((uint32_t)ck_to_bytef(c.r * 255.0f) << 24) | ((uint32_t)ck_to_bytef(c.g * 255.0f) << 16) |
           ((uint32_t)ck_to_bytef(c.b * 255.0f) << 8) | (uint32_t)ck_to_bytef(c.a * 255.0f);
}
/* 0xAABBGGRR (little-endian RGBA8 byte order) <-> ck_color */
static inline ck_color ck_color_from_abgr(uint32_t abgr) {
    return ck_color_rgba8((uint8_t)abgr, (uint8_t)(abgr >> 8), (uint8_t)(abgr >> 16), (uint8_t)(abgr >> 24));
}
static inline uint32_t ck_color_to_abgr(ck_color c) {
    return (uint32_t)ck_to_bytef(c.r * 255.0f) | ((uint32_t)ck_to_bytef(c.g * 255.0f) << 8) |
           ((uint32_t)ck_to_bytef(c.b * 255.0f) << 16) | ((uint32_t)ck_to_bytef(c.a * 255.0f) << 24);
}
static inline ck_color ck_color_lerp(ck_color a, ck_color b, float t) {
    return (ck_color){ck_lerpf(a.r, b.r, t), ck_lerpf(a.g, b.g, t), ck_lerpf(a.b, b.b, t), ck_lerpf(a.a, b.a, t)};
}
static inline ck_color ck_color_premul(ck_color c) { return (ck_color){c.r * c.a, c.g * c.a, c.b * c.a, c.a}; }

/* h in degrees [0, 360), s/v/l in [0, 1]. */
ck_color ck_color_from_hsv(float h_deg, float s, float v, float a);
void ck_color_to_hsv(ck_color c, float *h_deg, float *s, float *v);
ck_color ck_color_from_hsl(float h_deg, float s, float l, float a);
void ck_color_to_hsl(ck_color c, float *h_deg, float *s, float *l);
ck_color ck_color_to_linear(ck_color srgb);
ck_color ck_color_to_srgb(ck_color linear);

#endif
