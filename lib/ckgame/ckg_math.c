/* ckg_math.c - 4x4 matrices, quaternions and color space conversions. See ckg_math.h. */
#include "ckgame/ckg_math.h"
#if defined(__ARM_NEON) || defined(__aarch64__)
#include <arm_neon.h>
#define CK_ARM_NEON 1
#endif

/* ================================ quaternion ================================ */

ck_quat ck_quat_from_axis_angle(ck_v3 axis, float rad) {
    ck_v3 n = ck_v3_norm(axis);
    if (ck_v3_len_sq(n) == 0.0f) return ck_quat_id();
    float s, c;
    ck_sincosf(rad * 0.5f, &s, &c);
    return (ck_quat){n.x * s, n.y * s, n.z * s, c};
}

ck_quat ck_quat_from_euler(float pitch, float yaw, float roll) {
    float sp, cp, sy, cy, sr, cr;
    ck_sincosf(pitch * 0.5f, &sp, &cp);
    ck_sincosf(yaw * 0.5f, &sy, &cy);
    ck_sincosf(roll * 0.5f, &sr, &cr);
    /* q = q_yaw * q_pitch * q_roll */
    return (ck_quat){
        cy * sp * cr + sy * cp * sr,
        sy * cp * cr - cy * sp * sr,
        cy * cp * sr - sy * sp * cr,
        cy * cp * cr + sy * sp * sr,
    };
}

ck_v3 ck_quat_to_euler(ck_quat q) {
    q = ck_quat_norm(q);
    float sinp = 2.0f * (q.w * q.x - q.y * q.z);
    float pitch = ck_fabsf(sinp) >= 1.0f ? ck_copysignf((float)(CK_PI * 0.5), sinp) : ck_asinf(sinp);
    float yaw = ck_atan2f(2.0f * (q.w * q.y + q.x * q.z), 1.0f - 2.0f * (q.x * q.x + q.y * q.y));
    float roll = ck_atan2f(2.0f * (q.w * q.z + q.x * q.y), 1.0f - 2.0f * (q.x * q.x + q.z * q.z));
    return (ck_v3){pitch, yaw, roll};
}

ck_quat ck_quat_mul(ck_quat a, ck_quat b) {
    return (ck_quat){
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

ck_quat ck_quat_norm(ck_quat q) {
    float l2 = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (l2 <= 0.0f) return ck_quat_id();
    float inv = 1.0f / ck_sqrtf(l2);
    return (ck_quat){q.x * inv, q.y * inv, q.z * inv, q.w * inv};
}

ck_v3 ck_quat_rotate_v3(ck_quat q, ck_v3 v) {
    ck_v3 u = {q.x, q.y, q.z};
    ck_v3 t = ck_v3_scale(ck_v3_cross(u, v), 2.0f);
    return ck_v3_add(v, ck_v3_add(ck_v3_scale(t, q.w), ck_v3_cross(u, t)));
}

ck_quat ck_quat_nlerp(ck_quat a, ck_quat b, float t) {
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) b = (ck_quat){-b.x, -b.y, -b.z, -b.w};
    return ck_quat_norm((ck_quat){
        ck_lerpf(a.x, b.x, t),
        ck_lerpf(a.y, b.y, t),
        ck_lerpf(a.z, b.z, t),
        ck_lerpf(a.w, b.w, t),
    });
}

ck_quat ck_quat_slerp(ck_quat a, ck_quat b, float t) {
    a = ck_quat_norm(a);
    b = ck_quat_norm(b);
    float dot = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (dot < 0.0f) {
        dot = -dot;
        b = (ck_quat){-b.x, -b.y, -b.z, -b.w};
    }
    if (dot > 0.9995f) return ck_quat_nlerp(a, b, t);
    float theta = ck_acosf(ck_clampf(dot, -1.0f, 1.0f));
    float inv_sin = 1.0f / ck_sinf(theta);
    float wa = ck_sinf((1.0f - t) * theta) * inv_sin;
    float wb = ck_sinf(t * theta) * inv_sin;
    return ck_quat_norm((ck_quat){
        a.x * wa + b.x * wb,
        a.y * wa + b.y * wb,
        a.z * wa + b.z * wb,
        a.w * wa + b.w * wb,
    });
}

/* ================================ 4x4 matrix ================================ */

ck_m4 ck_m4_id(void) {
    ck_m4 r = {0};
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_m4_mul(ck_m4 a, ck_m4 b) {
    ck_m4 r;
#ifdef CK_X86_SIMD
    __m128 a0 = _mm_loadu_ps(a.m + 0);
    __m128 a1 = _mm_loadu_ps(a.m + 4);
    __m128 a2 = _mm_loadu_ps(a.m + 8);
    __m128 a3 = _mm_loadu_ps(a.m + 12);
    for (int c = 0; c < 4; c++) {
        __m128 col = _mm_mul_ps(a0, _mm_set1_ps(b.m[c * 4 + 0]));
        col = _mm_add_ps(col, _mm_mul_ps(a1, _mm_set1_ps(b.m[c * 4 + 1])));
        col = _mm_add_ps(col, _mm_mul_ps(a2, _mm_set1_ps(b.m[c * 4 + 2])));
        col = _mm_add_ps(col, _mm_mul_ps(a3, _mm_set1_ps(b.m[c * 4 + 3])));
        _mm_storeu_ps(r.m + c * 4, col);
    }
#elif defined(CK_ARM_NEON)
    float32x4_t a0 = vld1q_f32(a.m + 0);
    float32x4_t a1 = vld1q_f32(a.m + 4);
    float32x4_t a2 = vld1q_f32(a.m + 8);
    float32x4_t a3 = vld1q_f32(a.m + 12);
    for (int c = 0; c < 4; c++) {
        float32x4_t col = vmulq_n_f32(a0, b.m[c * 4 + 0]);
        col = vaddq_f32(col, vmulq_n_f32(a1, b.m[c * 4 + 1]));
        col = vaddq_f32(col, vmulq_n_f32(a2, b.m[c * 4 + 2]));
        col = vaddq_f32(col, vmulq_n_f32(a3, b.m[c * 4 + 3]));
        vst1q_f32(r.m + c * 4, col);
    }
#else
    for (int c = 0; c < 4; c++) {
        float b0 = b.m[c * 4 + 0], b1 = b.m[c * 4 + 1], b2 = b.m[c * 4 + 2], b3 = b.m[c * 4 + 3];
        r.m[c * 4 + 0] = a.m[0] * b0 + a.m[4] * b1 + a.m[8] * b2 + a.m[12] * b3;
        r.m[c * 4 + 1] = a.m[1] * b0 + a.m[5] * b1 + a.m[9] * b2 + a.m[13] * b3;
        r.m[c * 4 + 2] = a.m[2] * b0 + a.m[6] * b1 + a.m[10] * b2 + a.m[14] * b3;
        r.m[c * 4 + 3] = a.m[3] * b0 + a.m[7] * b1 + a.m[11] * b2 + a.m[15] * b3;
    }
#endif
    return r;
}

ck_v4 ck_m4_mul_v4(ck_m4 m, ck_v4 v) {
#ifdef CK_X86_SIMD
    __m128 res = _mm_mul_ps(_mm_loadu_ps(m.m + 0), _mm_set1_ps(v.x));
    res = _mm_add_ps(res, _mm_mul_ps(_mm_loadu_ps(m.m + 4), _mm_set1_ps(v.y)));
    res = _mm_add_ps(res, _mm_mul_ps(_mm_loadu_ps(m.m + 8), _mm_set1_ps(v.z)));
    res = _mm_add_ps(res, _mm_mul_ps(_mm_loadu_ps(m.m + 12), _mm_set1_ps(v.w)));
    ck_v4 out;
    _mm_storeu_ps(&out.x, res);
    return out;
#elif defined(CK_ARM_NEON)
    float32x4_t res = vmulq_n_f32(vld1q_f32(m.m + 0), v.x);
    res = vaddq_f32(res, vmulq_n_f32(vld1q_f32(m.m + 4), v.y));
    res = vaddq_f32(res, vmulq_n_f32(vld1q_f32(m.m + 8), v.z));
    res = vaddq_f32(res, vmulq_n_f32(vld1q_f32(m.m + 12), v.w));
    ck_v4 out;
    vst1q_f32(&out.x, res);
    return out;
#else
    return (ck_v4){
        m.m[0] * v.x + m.m[4] * v.y + m.m[8] * v.z + m.m[12] * v.w,
        m.m[1] * v.x + m.m[5] * v.y + m.m[9] * v.z + m.m[13] * v.w,
        m.m[2] * v.x + m.m[6] * v.y + m.m[10] * v.z + m.m[14] * v.w,
        m.m[3] * v.x + m.m[7] * v.y + m.m[11] * v.z + m.m[15] * v.w,
    };
#endif
}

ck_v3 ck_m4_mul_point(ck_m4 m, ck_v3 p) {
    ck_v4 v = ck_m4_mul_v4(m, (ck_v4){p.x, p.y, p.z, 1.0f});
    if (v.w != 0.0f && v.w != 1.0f) {
        float inv = 1.0f / v.w;
        return (ck_v3){v.x * inv, v.y * inv, v.z * inv};
    }
    return (ck_v3){v.x, v.y, v.z};
}

ck_v3 ck_m4_mul_dir(ck_m4 m, ck_v3 d) {
    return (ck_v3){
        m.m[0] * d.x + m.m[4] * d.y + m.m[8] * d.z,
        m.m[1] * d.x + m.m[5] * d.y + m.m[9] * d.z,
        m.m[2] * d.x + m.m[6] * d.y + m.m[10] * d.z,
    };
}

ck_m4 ck_m4_translate(ck_v3 t) {
    ck_m4 r = ck_m4_id();
    r.m[12] = t.x, r.m[13] = t.y, r.m[14] = t.z;
    return r;
}

ck_m4 ck_m4_scale(ck_v3 s) {
    ck_m4 r = {0};
    r.m[0] = s.x, r.m[5] = s.y, r.m[10] = s.z, r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_m4_rotate_x(float rad) {
    float s, c;
    ck_sincosf(rad, &s, &c);
    ck_m4 r = ck_m4_id();
    r.m[5] = c, r.m[6] = s, r.m[9] = -s, r.m[10] = c;
    return r;
}

ck_m4 ck_m4_rotate_y(float rad) {
    float s, c;
    ck_sincosf(rad, &s, &c);
    ck_m4 r = ck_m4_id();
    r.m[0] = c, r.m[2] = -s, r.m[8] = s, r.m[10] = c;
    return r;
}

ck_m4 ck_m4_rotate_z(float rad) {
    float s, c;
    ck_sincosf(rad, &s, &c);
    ck_m4 r = ck_m4_id();
    r.m[0] = c, r.m[1] = s, r.m[4] = -s, r.m[5] = c;
    return r;
}

ck_m4 ck_m4_rotate_axis(ck_v3 axis, float rad) { return ck_m4_from_quat(ck_quat_from_axis_angle(axis, rad)); }

ck_m4 ck_m4_from_quat(ck_quat q) {
    q = ck_quat_norm(q);
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    ck_m4 r = ck_m4_id();
    r.m[0] = 1.0f - 2.0f * (yy + zz);
    r.m[1] = 2.0f * (xy + wz);
    r.m[2] = 2.0f * (xz - wy);
    r.m[4] = 2.0f * (xy - wz);
    r.m[5] = 1.0f - 2.0f * (xx + zz);
    r.m[6] = 2.0f * (yz + wx);
    r.m[8] = 2.0f * (xz + wy);
    r.m[9] = 2.0f * (yz - wx);
    r.m[10] = 1.0f - 2.0f * (xx + yy);
    return r;
}

ck_quat ck_quat_from_m4(ck_m4 m) {
    float m00 = m.m[0], m11 = m.m[5], m22 = m.m[10];
    float tr = m00 + m11 + m22;
    ck_quat q;
    if (tr > 0.0f) {
        float s = ck_sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (m.m[6] - m.m[9]) / s;
        q.y = (m.m[8] - m.m[2]) / s;
        q.z = (m.m[1] - m.m[4]) / s;
    } else if (m00 > m11 && m00 > m22) {
        float s = ck_sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q.w = (m.m[6] - m.m[9]) / s;
        q.x = 0.25f * s;
        q.y = (m.m[4] + m.m[1]) / s;
        q.z = (m.m[8] + m.m[2]) / s;
    } else if (m11 > m22) {
        float s = ck_sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q.w = (m.m[8] - m.m[2]) / s;
        q.x = (m.m[4] + m.m[1]) / s;
        q.y = 0.25f * s;
        q.z = (m.m[9] + m.m[6]) / s;
    } else {
        float s = ck_sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q.w = (m.m[1] - m.m[4]) / s;
        q.x = (m.m[8] + m.m[2]) / s;
        q.y = (m.m[9] + m.m[6]) / s;
        q.z = 0.25f * s;
    }
    return ck_quat_norm(q);
}

ck_m4 ck_m4_trs(ck_v3 pos, ck_quat rot, ck_v3 scale) {
    ck_quat q = ck_quat_norm(rot);
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    float xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    float wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    ck_m4 r;
    r.m[0] = (1.0f - 2.0f * (yy + zz)) * scale.x;
    r.m[1] = (2.0f * (xy + wz)) * scale.x;
    r.m[2] = (2.0f * (xz - wy)) * scale.x;
    r.m[3] = 0.0f;
    r.m[4] = (2.0f * (xy - wz)) * scale.y;
    r.m[5] = (1.0f - 2.0f * (xx + zz)) * scale.y;
    r.m[6] = (2.0f * (yz + wx)) * scale.y;
    r.m[7] = 0.0f;
    r.m[8] = (2.0f * (xz + wy)) * scale.z;
    r.m[9] = (2.0f * (yz - wx)) * scale.z;
    r.m[10] = (1.0f - 2.0f * (xx + yy)) * scale.z;
    r.m[11] = 0.0f;
    r.m[12] = pos.x;
    r.m[13] = pos.y;
    r.m[14] = pos.z;
    r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_m4_transpose(ck_m4 m) {
    ck_m4 r;
    for (int c = 0; c < 4; c++)
        for (int row = 0; row < 4; row++) r.m[c * 4 + row] = m.m[row * 4 + c];
    return r;
}

ck_m4 ck_m4_inverse(ck_m4 a, bool *ok) {
    /* 2x2 subdeterminant factorization: computes each shared 2x2 minor once (~80 muls instead of 192). */
    const float *m = a.m;
    float s0 = m[0] * m[5] - m[4] * m[1];
    float s1 = m[0] * m[6] - m[4] * m[2];
    float s2 = m[0] * m[7] - m[4] * m[3];
    float s3 = m[1] * m[6] - m[5] * m[2];
    float s4 = m[1] * m[7] - m[5] * m[3];
    float s5 = m[2] * m[7] - m[6] * m[3];

    float c5 = m[10] * m[15] - m[14] * m[11];
    float c4 = m[9] * m[15] - m[13] * m[11];
    float c3 = m[9] * m[14] - m[13] * m[10];
    float c2 = m[8] * m[15] - m[12] * m[11];
    float c1 = m[8] * m[14] - m[12] * m[10];
    float c0 = m[8] * m[13] - m[12] * m[9];

    float det = s0 * c5 - s1 * c4 + s2 * c3 + s3 * c2 - s4 * c1 + s5 * c0;
    if (ck_fabsf(det) <= 1e-12f) {
        if (ok) *ok = false;
        return ck_m4_id();
    }
    if (ok) *ok = true;
    float inv = 1.0f / det;
    ck_m4 r;
    r.m[0] = (m[5] * c5 - m[6] * c4 + m[7] * c3) * inv;
    r.m[1] = (-m[1] * c5 + m[2] * c4 - m[3] * c3) * inv;
    r.m[2] = (m[13] * s5 - m[14] * s4 + m[15] * s3) * inv;
    r.m[3] = (-m[9] * s5 + m[10] * s4 - m[11] * s3) * inv;

    r.m[4] = (-m[4] * c5 + m[6] * c2 - m[7] * c1) * inv;
    r.m[5] = (m[0] * c5 - m[2] * c2 + m[3] * c1) * inv;
    r.m[6] = (-m[12] * s5 + m[14] * s2 - m[15] * s1) * inv;
    r.m[7] = (m[8] * s5 - m[10] * s2 + m[11] * s1) * inv;

    r.m[8] = (m[4] * c4 - m[5] * c2 + m[7] * c0) * inv;
    r.m[9] = (-m[0] * c4 + m[1] * c2 - m[3] * c0) * inv;
    r.m[10] = (m[12] * s4 - m[13] * s2 + m[15] * s0) * inv;
    r.m[11] = (-m[8] * s4 + m[9] * s2 - m[11] * s0) * inv;

    r.m[12] = (-m[4] * c3 + m[5] * c1 - m[6] * c0) * inv;
    r.m[13] = (m[0] * c3 - m[1] * c1 + m[2] * c0) * inv;
    r.m[14] = (-m[12] * s3 + m[13] * s1 - m[14] * s0) * inv;
    r.m[15] = (m[8] * s3 - m[9] * s1 + m[10] * s0) * inv;
    return r;
}

ck_m4 ck_m4_ortho_no(float left, float right, float bottom, float top, float znear, float zfar) {
    ck_m4 r = {0};
    float rl = right - left, tb = top - bottom, fn = zfar - znear;
    if (rl == 0.0f || tb == 0.0f || fn == 0.0f) return ck_m4_id();
    r.m[0] = 2.0f / rl;
    r.m[5] = 2.0f / tb;
    r.m[10] = -2.0f / fn;
    r.m[12] = -(right + left) / rl;
    r.m[13] = -(top + bottom) / tb;
    r.m[14] = -(zfar + znear) / fn;
    r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_m4_ortho_zo(float left, float right, float bottom, float top, float znear, float zfar) {
    ck_m4 r = {0};
    float rl = right - left, tb = top - bottom, fn = zfar - znear;
    if (rl == 0.0f || tb == 0.0f || fn == 0.0f) return ck_m4_id();
    r.m[0] = 2.0f / rl;
    r.m[5] = 2.0f / tb;
    r.m[10] = -1.0f / fn;
    r.m[12] = -(right + left) / rl;
    r.m[13] = -(top + bottom) / tb;
    r.m[14] = -znear / fn;
    r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_m4_perspective_no(float fov_y_rad, float aspect, float znear, float zfar) {
    ck_m4 r = {0};
    float f = 1.0f / ck_tanf(fov_y_rad * 0.5f);
    float nf = znear - zfar;
    if (aspect == 0.0f || nf == 0.0f) return ck_m4_id();
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = (zfar + znear) / nf;
    r.m[11] = -1.0f;
    r.m[14] = (2.0f * zfar * znear) / nf;
    return r;
}

ck_m4 ck_m4_perspective_zo(float fov_y_rad, float aspect, float znear, float zfar) {
    ck_m4 r = {0};
    float f = 1.0f / ck_tanf(fov_y_rad * 0.5f);
    float nf = znear - zfar;
    if (aspect == 0.0f || nf == 0.0f) return ck_m4_id();
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = zfar / nf;
    r.m[11] = -1.0f;
    r.m[14] = (zfar * znear) / nf;
    return r;
}

ck_m4 ck_m4_look_at(ck_v3 eye, ck_v3 target, ck_v3 up) {
    ck_v3 f = ck_v3_norm(ck_v3_sub(target, eye));
    ck_v3 s = ck_v3_norm(ck_v3_cross(f, up));
    ck_v3 u = ck_v3_cross(s, f);
    ck_m4 r = ck_m4_id();
    r.m[0] = s.x, r.m[4] = s.y, r.m[8] = s.z;
    r.m[1] = u.x, r.m[5] = u.y, r.m[9] = u.z;
    r.m[2] = -f.x, r.m[6] = -f.y, r.m[10] = -f.z;
    r.m[12] = -ck_v3_dot(s, eye);
    r.m[13] = -ck_v3_dot(u, eye);
    r.m[14] = ck_v3_dot(f, eye);
    return r;
}

/* ================================ color ================================ */

ck_color ck_color_from_hsv(float h_deg, float s, float v, float a) {
    float h = ck_wrapf(h_deg, 0.0f, 360.0f) * (1.0f / 60.0f);
    s = ck_clamp01f(s);
    v = ck_clamp01f(v);
    int sector = (int)h;
    float f = h - (float)sector;
    float c = v * s;
    float x = c * ((sector & 1) ? (1.0f - f) : f);
    float m = v - c;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    switch (sector) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return (ck_color){r + m, g + m, b + m, a};
}

void ck_color_to_hsv(ck_color c, float *h_deg, float *s, float *v) {
    float hi = ck_fmaxf(c.r, ck_fmaxf(c.g, c.b));
    float lo = ck_fminf(c.r, ck_fminf(c.g, c.b));
    float d = hi - lo;
    float h = 0.0f;
    if (d > 1e-6f) {
        float inv_d = 60.0f / d;
        if (hi == c.r) h = (c.g - c.b) * inv_d;
        else if (hi == c.g) h = (c.b - c.r) * inv_d + 120.0f;
        else h = (c.r - c.g) * inv_d + 240.0f;
        if (h < 0.0f) h += 360.0f;
    }
    if (h_deg) *h_deg = h;
    if (s) *s = hi > 1e-6f ? d / hi : 0.0f;
    if (v) *v = hi;
}

ck_color ck_color_from_hsl(float h_deg, float s, float l, float a) {
    float h = ck_wrapf(h_deg, 0.0f, 360.0f) * (1.0f / 60.0f);
    s = ck_clamp01f(s);
    l = ck_clamp01f(l);
    int sector = (int)h;
    float f = h - (float)sector;
    float c = (1.0f - ck_fabsf(2.0f * l - 1.0f)) * s;
    float x = c * ((sector & 1) ? (1.0f - f) : f);
    float m = l - c * 0.5f;
    float r = 0.0f, g = 0.0f, b = 0.0f;
    switch (sector) {
    case 0: r = c; g = x; break;
    case 1: r = x; g = c; break;
    case 2: g = c; b = x; break;
    case 3: g = x; b = c; break;
    case 4: r = x; b = c; break;
    default: r = c; b = x; break;
    }
    return (ck_color){r + m, g + m, b + m, a};
}

void ck_color_to_hsl(ck_color c, float *h_deg, float *s, float *l) {
    float hi = ck_fmaxf(c.r, ck_fmaxf(c.g, c.b));
    float lo = ck_fminf(c.r, ck_fminf(c.g, c.b));
    float d = hi - lo;
    float lum = (hi + lo) * 0.5f;
    float h = 0.0f, sat = 0.0f;
    if (d > 1e-6f) {
        float denom = 1.0f - ck_fabsf(2.0f * lum - 1.0f);
        sat = denom > 1e-6f ? d / denom : 0.0f;
        float inv_d = 60.0f / d;
        if (hi == c.r) h = (c.g - c.b) * inv_d;
        else if (hi == c.g) h = (c.b - c.r) * inv_d + 120.0f;
        else h = (c.r - c.g) * inv_d + 240.0f;
        if (h < 0.0f) h += 360.0f;
    }
    if (h_deg) *h_deg = h;
    if (s) *s = ck_clamp01f(sat);
    if (l) *l = lum;
}

static float srgb_to_lin_ch(float c) {
    c = ck_clamp01f(c);
    return c <= 0.04045f ? c / 12.92f : ck_powf((c + 0.055f) / 1.055f, 2.4f);
}

static float lin_to_srgb_ch(float c) {
    c = ck_clamp01f(c);
    return c <= 0.0031308f ? c * 12.92f : 1.055f * ck_powf(c, 1.0f / 2.4f) - 0.055f;
}

ck_color ck_color_to_linear(ck_color srgb) {
    return (ck_color){srgb_to_lin_ch(srgb.r), srgb_to_lin_ch(srgb.g), srgb_to_lin_ch(srgb.b), srgb.a};
}

ck_color ck_color_to_srgb(ck_color linear) {
    return (ck_color){lin_to_srgb_ch(linear.r), lin_to_srgb_ch(linear.g), lin_to_srgb_ch(linear.b), linear.a};
}
