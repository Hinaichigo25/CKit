/* ckg_time.c - fixed-timestep loop, timers, 30 Penner easings, damped springs and 2D/3D cameras. See ckg_time.h. */
#include "ckgame/ckg_time.h"
#include "ckgame/ckg_data.h"

/* ================================ fixed-timestep loop ================================ */

ck_loop ck_loop_init(double fixed_dt, double max_frame_dt) {
    ck_loop l = {0};
    l.fixed_dt = fixed_dt > 0.0 ? fixed_dt : 1.0 / 60.0;
    l.max_frame_dt = max_frame_dt > 0.0 ? max_frame_dt : 0.25;
    l.time_scale = 1.0;
    return l;
}

void ck_loop_tick(ck_loop *l, double real_dt) {
    if (real_dt < 0.0 || real_dt != real_dt) real_dt = 0.0;
    if (real_dt > 0.0) {
        double ms = real_dt * 1000.0;
        l->frame_ms = l->frame_ms > 0.0 ? l->frame_ms * 0.9 + ms * 0.1 : ms;
        l->fps = l->frame_ms > 0.0 ? 1000.0 / l->frame_ms : 0.0;
    }
    if (real_dt > l->max_frame_dt) real_dt = l->max_frame_dt;
    if (l->hitstop > 0.0) {
        if (real_dt <= l->hitstop) {
            l->hitstop -= real_dt;
            return;
        }
        real_dt -= l->hitstop;
        l->hitstop = 0.0;
    }
    double scaled = real_dt * (l->time_scale >= 0.0 ? l->time_scale : 0.0);
    l->accum += scaled;
    l->alpha = l->fixed_dt > 0.0 ? ck_clamp01(l->accum / l->fixed_dt) : 0.0;
}

bool ck_loop_step(ck_loop *l) {
    if (l->fixed_dt <= 0.0 || l->accum < l->fixed_dt) {
        l->alpha = l->fixed_dt > 0.0 ? ck_clamp01(l->accum / l->fixed_dt) : 0.0;
        return false;
    }
    l->accum -= l->fixed_dt;
    l->sim_time += l->fixed_dt;
    l->tick_count++;
    l->alpha = ck_clamp01(l->accum / l->fixed_dt);
    return true;
}

void ck_loop_hitstop(ck_loop *l, double seconds) {
    if (seconds > l->hitstop) l->hitstop = seconds;
}

/* ================================ countdown timer ================================ */

void ck_timer_start(ck_timer *t, float duration, bool repeat) {
    t->duration = duration;
    t->elapsed = 0.0f;
    t->repeat = repeat;
    t->active = duration > 0.0f;
}

void ck_timer_reset(ck_timer *t) {
    t->elapsed = 0.0f;
    t->active = t->duration > 0.0f;
}

int ck_timer_update(ck_timer *t, float dt) {
    if (!t->active || t->duration <= 0.0f || dt <= 0.0f) return 0;
    t->elapsed += dt;
    if (t->elapsed < t->duration) return 0;
    if (!t->repeat) {
        t->elapsed = t->duration;
        t->active = false;
        return 1;
    }
    int hits = (int)(t->elapsed / t->duration);
    t->elapsed -= (float)hits * t->duration;
    return hits;
}

/* ================================ 30 Penner easing curves ================================ */

static float ease_out_bounce(float t) {
    const float n1 = 7.5625f, d1 = 2.75f;
    if (t < 1.0f / d1) return n1 * t * t;
    if (t < 2.0f / d1) {
        t -= 1.5f / d1;
        return n1 * t * t + 0.75f;
    }
    if (t < 2.5f / d1) {
        t -= 2.25f / d1;
        return n1 * t * t + 0.9375f;
    }
    t -= 2.625f / d1;
    return n1 * t * t + 0.984375f;
}

float ck_ease_eval(ck_ease curve, float t) {
    t = ck_clamp01f(t);
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float pi = (float)CK_PI;
    const float c1 = 1.70158f;
    const float c2 = c1 * 1.525f;
    const float c3 = c1 + 1.0f;
    const float c4 = (float)(CK_TAU / 3.0);
    const float c5 = (float)(CK_TAU / 4.5);

    switch (curve) {
    case CK_EASE_LINEAR: return t;
    case CK_EASE_IN_QUAD: return t * t;
    case CK_EASE_OUT_QUAD: { float u = 1.0f - t; return 1.0f - u * u; }
    case CK_EASE_IN_OUT_QUAD: { float u = -2.0f * t + 2.0f; return t < 0.5f ? 2.0f * t * t : 1.0f - u * u * 0.5f; }
    case CK_EASE_IN_CUBIC: return t * t * t;
    case CK_EASE_OUT_CUBIC: { float u = 1.0f - t; return 1.0f - u * u * u; }
    case CK_EASE_IN_OUT_CUBIC: { float u = -2.0f * t + 2.0f; return t < 0.5f ? 4.0f * t * t * t : 1.0f - u * u * u * 0.5f; }
    case CK_EASE_IN_QUART: { float t2 = t * t; return t2 * t2; }
    case CK_EASE_OUT_QUART: { float u = 1.0f - t, u2 = u * u; return 1.0f - u2 * u2; }
    case CK_EASE_IN_OUT_QUART: {
        if (t < 0.5f) { float t2 = t * t; return 8.0f * t2 * t2; }
        float u = -2.0f * t + 2.0f, u2 = u * u;
        return 1.0f - u2 * u2 * 0.5f;
    }
    case CK_EASE_IN_QUINT: { float t2 = t * t; return t2 * t2 * t; }
    case CK_EASE_OUT_QUINT: { float u = 1.0f - t, u2 = u * u; return 1.0f - u2 * u2 * u; }
    case CK_EASE_IN_OUT_QUINT: {
        if (t < 0.5f) { float t2 = t * t; return 16.0f * t2 * t2 * t; }
        float u = -2.0f * t + 2.0f, u2 = u * u;
        return 1.0f - u2 * u2 * u * 0.5f;
    }
    case CK_EASE_IN_SINE: return 1.0f - ck_cosf(t * pi * 0.5f);
    case CK_EASE_OUT_SINE: return ck_sinf(t * pi * 0.5f);
    case CK_EASE_IN_OUT_SINE: return -(ck_cosf(pi * t) - 1.0f) * 0.5f;
    case CK_EASE_IN_EXPO: return ck_exp2f(10.0f * t - 10.0f);
    case CK_EASE_OUT_EXPO: return 1.0f - ck_exp2f(-10.0f * t);
    case CK_EASE_IN_OUT_EXPO: return t < 0.5f ? ck_exp2f(20.0f * t - 10.0f) * 0.5f : (2.0f - ck_exp2f(-20.0f * t + 10.0f)) * 0.5f;
    case CK_EASE_IN_CIRC: return 1.0f - ck_sqrtf(1.0f - t * t);
    case CK_EASE_OUT_CIRC: return ck_sqrtf(1.0f - (t - 1.0f) * (t - 1.0f));
    case CK_EASE_IN_OUT_CIRC:
        return t < 0.5f ? (1.0f - ck_sqrtf(1.0f - 4.0f * t * t)) * 0.5f
                        : (ck_sqrtf(1.0f - (-2.0f * t + 2.0f) * (-2.0f * t + 2.0f)) + 1.0f) * 0.5f;
    case CK_EASE_IN_BACK: return c3 * t * t * t - c1 * t * t;
    case CK_EASE_OUT_BACK: {
        float u = t - 1.0f;
        return 1.0f + c3 * u * u * u + c1 * u * u;
    }
    case CK_EASE_IN_OUT_BACK: {
        if (t < 0.5f) return (4.0f * t * t * ((c2 + 1.0f) * 2.0f * t - c2)) * 0.5f;
        float u = 2.0f * t - 2.0f;
        return (u * u * ((c2 + 1.0f) * u + c2) + 2.0f) * 0.5f;
    }
    case CK_EASE_IN_ELASTIC: return -ck_exp2f(10.0f * t - 10.0f) * ck_sinf((t * 10.0f - 10.75f) * c4);
    case CK_EASE_OUT_ELASTIC: return ck_exp2f(-10.0f * t) * ck_sinf((t * 10.0f - 0.75f) * c4) + 1.0f;
    case CK_EASE_IN_OUT_ELASTIC:
        return t < 0.5f ? -(ck_exp2f(20.0f * t - 10.0f) * ck_sinf((20.0f * t - 11.125f) * c5)) * 0.5f
                        : (ck_exp2f(-20.0f * t + 10.0f) * ck_sinf((20.0f * t - 11.125f) * c5)) * 0.5f + 1.0f;
    case CK_EASE_IN_BOUNCE: return 1.0f - ease_out_bounce(1.0f - t);
    case CK_EASE_OUT_BOUNCE: return ease_out_bounce(t);
    case CK_EASE_IN_OUT_BOUNCE:
        return t < 0.5f ? (1.0f - ease_out_bounce(1.0f - 2.0f * t)) * 0.5f : (1.0f + ease_out_bounce(2.0f * t - 1.0f)) * 0.5f;
    default: return t;
    }
}

/* ================================ damped harmonic springs ================================ */

/* Semi-implicit Euler with implicit damping/stiffness denominator: unconditionally stable for any dt >= 0. */
static inline void spring_step_coeff(float *pos, float *vel, float target, float f, float hoo, float hhoo, float det_inv, float dt) {
    float x = f * (*pos) + dt * (*vel) + hhoo * target;
    float v = (*vel) + hoo * (target - *pos);
    *pos = x * det_inv;
    *vel = v * det_inv;
}

void ck_spring_step(ck_spring *s, float target, float freq_hz, float damping_ratio, float dt) {
    if (dt <= 0.0f || freq_hz <= 0.0f) return;
    float omega = freq_hz * (float)CK_TAU;
    float zeta = damping_ratio < 0.0f ? 0.0f : damping_ratio;
    float f = 1.0f + 2.0f * dt * zeta * omega;
    float hoo = dt * omega * omega;
    float hhoo = dt * hoo;
    float det_inv = 1.0f / (f + hhoo);
    spring_step_coeff(&s->pos, &s->vel, target, f, hoo, hhoo, det_inv, dt);
}

void ck_spring2_step(ck_spring2 *s, ck_v2 target, float freq_hz, float damping_ratio, float dt) {
    if (dt <= 0.0f || freq_hz <= 0.0f) return;
    float omega = freq_hz * (float)CK_TAU;
    float zeta = damping_ratio < 0.0f ? 0.0f : damping_ratio;
    float f = 1.0f + 2.0f * dt * zeta * omega;
    float hoo = dt * omega * omega;
    float hhoo = dt * hoo;
    float det_inv = 1.0f / (f + hhoo);
    spring_step_coeff(&s->pos.x, &s->vel.x, target.x, f, hoo, hhoo, det_inv, dt);
    spring_step_coeff(&s->pos.y, &s->vel.y, target.y, f, hoo, hhoo, det_inv, dt);
}

void ck_spring3_step(ck_spring3 *s, ck_v3 target, float freq_hz, float damping_ratio, float dt) {
    if (dt <= 0.0f || freq_hz <= 0.0f) return;
    float omega = freq_hz * (float)CK_TAU;
    float zeta = damping_ratio < 0.0f ? 0.0f : damping_ratio;
    float f = 1.0f + 2.0f * dt * zeta * omega;
    float hoo = dt * omega * omega;
    float hhoo = dt * hoo;
    float det_inv = 1.0f / (f + hhoo);
    spring_step_coeff(&s->pos.x, &s->vel.x, target.x, f, hoo, hhoo, det_inv, dt);
    spring_step_coeff(&s->pos.y, &s->vel.y, target.y, f, hoo, hhoo, det_inv, dt);
    spring_step_coeff(&s->pos.z, &s->vel.z, target.z, f, hoo, hhoo, det_inv, dt);
}

/* ================================ 2D camera ================================ */

ck_cam2 ck_cam2_init(float viewport_w, float viewport_h) {
    ck_cam2 c = {0};
    c.zoom = 1.0f;
    c.viewport = (ck_v2){viewport_w, viewport_h};
    c.trauma_decay = 1.5f;
    c.max_shake_offset = 16.0f;
    c.max_shake_angle = 0.05f;
    return c;
}

void ck_cam2_follow(ck_cam2 *c, ck_v2 target, float half_life, float dt) {
    c->pos = ck_v2_damp(c->pos, target, half_life, dt);
}

void ck_cam2_shake(ck_cam2 *c, float add_trauma) {
    c->trauma = ck_clamp01f(c->trauma + add_trauma);
}

void ck_cam2_update(ck_cam2 *c, float dt) {
    if (c->zoom <= 0.0f) c->zoom = 1.0f;
    if (c->has_bounds) {
        ck_v2 half = ck_v2_scale(c->viewport, 0.5f / c->zoom);
        ck_v2 bsize = ck_rect_size(c->bounds);
        if (bsize.x <= half.x * 2.0f) c->pos.x = ck_rect_mid(c->bounds).x;
        else c->pos.x = ck_clampf(c->pos.x, c->bounds.min.x + half.x, c->bounds.max.x - half.x);
        if (bsize.y <= half.y * 2.0f) c->pos.y = ck_rect_mid(c->bounds).y;
        else c->pos.y = ck_clampf(c->pos.y, c->bounds.min.y + half.y, c->bounds.max.y - half.y);
    }
    if (c->trauma > 0.0f) {
        c->shake_time += dt * 25.0f;
        float amt = c->trauma * c->trauma;
        c->shake_offset.x = c->max_shake_offset * amt * ck_noise2(c->shake_time, 1.3f, 101u);
        c->shake_offset.y = c->max_shake_offset * amt * ck_noise2(c->shake_time, 7.9f, 202u);
        c->shake_angle = c->max_shake_angle * amt * ck_noise2(c->shake_time, 15.1f, 303u);
        c->trauma = ck_clamp01f(c->trauma - c->trauma_decay * dt);
    } else {
        c->shake_offset = (ck_v2){0, 0};
        c->shake_angle = 0.0f;
    }
}

ck_v2 ck_cam2_world_to_screen(const ck_cam2 *c, ck_v2 world) {
    float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    ck_v2 rel = ck_v2_sub(world, ck_v2_add(c->pos, c->shake_offset));
    rel = ck_v2_rotate(rel, -(c->rotation + c->shake_angle));
    if (c->y_up) rel.y = -rel.y;
    rel = ck_v2_scale(rel, zoom);
    return ck_v2_add(rel, ck_v2_scale(c->viewport, 0.5f));
}

ck_v2 ck_cam2_screen_to_world(const ck_cam2 *c, ck_v2 screen) {
    float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    ck_v2 rel = ck_v2_scale(ck_v2_sub(screen, ck_v2_scale(c->viewport, 0.5f)), 1.0f / zoom);
    if (c->y_up) rel.y = -rel.y;
    rel = ck_v2_rotate(rel, c->rotation + c->shake_angle);
    return ck_v2_add(rel, ck_v2_add(c->pos, c->shake_offset));
}

static ck_m4 cam2_matrix_impl(const ck_cam2 *c, bool zo) {
    float zoom = c->zoom > 0.0f ? c->zoom : 1.0f;
    float w = c->viewport.x > 0.0f ? c->viewport.x : 1.0f;
    float h = c->viewport.y > 0.0f ? c->viewport.y : 1.0f;
    float sx = (2.0f * zoom) / w;
    float sy = (c->y_up ? 2.0f : -2.0f) * zoom / h;
    float s, co;
    ck_sincosf(-(c->rotation + c->shake_angle), &s, &co);
    float px = c->pos.x + c->shake_offset.x;
    float py = c->pos.y + c->shake_offset.y;

    ck_m4 r = {0};
    r.m[0] = sx * co;
    r.m[1] = sy * s;
    r.m[4] = -sx * s;
    r.m[5] = sy * co;
    r.m[10] = zo ? -0.5f : -1.0f;
    r.m[12] = -(r.m[0] * px + r.m[4] * py);
    r.m[13] = -(r.m[1] * px + r.m[5] * py);
    r.m[14] = zo ? 0.5f : 0.0f;
    r.m[15] = 1.0f;
    return r;
}

ck_m4 ck_cam2_matrix(const ck_cam2 *c) { return cam2_matrix_impl(c, false); }
ck_m4 ck_cam2_matrix_zo(const ck_cam2 *c) { return cam2_matrix_impl(c, true); }

/* ================================ 3D camera ================================ */

ck_cam3 ck_cam3_init(float aspect) {
    ck_cam3 c = {0};
    c.fov_y = (float)(CK_PI / 3.0);
    c.aspect = aspect > 0.0f ? aspect : 16.0f / 9.0f;
    c.znear = 0.1f;
    c.zfar = 1000.0f;
    c.trauma_decay = 1.5f;
    c.max_shake_angle = 0.04f;
    return c;
}

static ck_quat cam3_orient(const ck_cam3 *c) {
    float pitch = ck_clampf(c->pitch + c->shake_euler.x, -(float)(CK_PI * 0.499), (float)(CK_PI * 0.499));
    return ck_quat_from_euler(pitch, c->yaw + c->shake_euler.y, c->roll + c->shake_euler.z);
}

ck_v3 ck_cam3_forward(const ck_cam3 *c) { return ck_quat_rotate_v3(cam3_orient(c), (ck_v3){0, 0, -1}); }
ck_v3 ck_cam3_right(const ck_cam3 *c) { return ck_quat_rotate_v3(cam3_orient(c), (ck_v3){1, 0, 0}); }
ck_v3 ck_cam3_up(const ck_cam3 *c) { return ck_quat_rotate_v3(cam3_orient(c), (ck_v3){0, 1, 0}); }

void ck_cam3_look_at(ck_cam3 *c, ck_v3 target) {
    ck_v3 d = ck_v3_norm(ck_v3_sub(target, c->pos));
    if (ck_v3_len_sq(d) == 0.0f) return;
    c->pitch = ck_asinf(ck_clampf(d.y, -1.0f, 1.0f));
    c->yaw = ck_atan2f(-d.x, -d.z);
    c->roll = 0.0f;
}

void ck_cam3_shake(ck_cam3 *c, float add_trauma) { c->trauma = ck_clamp01f(c->trauma + add_trauma); }

void ck_cam3_update(ck_cam3 *c, float dt) {
    if (c->trauma > 0.0f) {
        c->shake_time += dt * 25.0f;
        float amt = c->trauma * c->trauma;
        c->shake_euler.x = c->max_shake_angle * amt * ck_noise2(c->shake_time, 2.1f, 401u);
        c->shake_euler.y = c->max_shake_angle * amt * ck_noise2(c->shake_time, 9.7f, 502u);
        c->shake_euler.z = c->max_shake_angle * amt * ck_noise2(c->shake_time, 18.3f, 603u);
        c->trauma = ck_clamp01f(c->trauma - c->trauma_decay * dt);
    } else {
        c->shake_euler = (ck_v3){0, 0, 0};
    }
}

ck_m4 ck_cam3_view(const ck_cam3 *c) {
    ck_quat q = cam3_orient(c);
    ck_m4 r = ck_m4_from_quat(ck_quat_conj(q));
    ck_v3 p = c->pos;
    r.m[12] = -(r.m[0] * p.x + r.m[4] * p.y + r.m[8] * p.z);
    r.m[13] = -(r.m[1] * p.x + r.m[5] * p.y + r.m[9] * p.z);
    r.m[14] = -(r.m[2] * p.x + r.m[6] * p.y + r.m[10] * p.z);
    return r;
}

ck_m4 ck_cam3_proj_no(const ck_cam3 *c) { return ck_m4_perspective_no(c->fov_y, c->aspect, c->znear, c->zfar); }
ck_m4 ck_cam3_proj_zo(const ck_cam3 *c) { return ck_m4_perspective_zo(c->fov_y, c->aspect, c->znear, c->zfar); }

ck_ray3 ck_cam3_screen_ray(const ck_cam3 *c, float ndc_x, float ndc_y) {
    ck_quat q = cam3_orient(c);
    float nf = c->znear - c->zfar;
    if (c->aspect == 0.0f || nf == 0.0f) return (ck_ray3){c->pos, ck_quat_rotate_v3(q, (ck_v3){0.0f, 0.0f, -1.0f})};
    float tan_half = ck_tanf(c->fov_y * 0.5f);
    ck_v3 dir_view = {ndc_x * c->aspect * tan_half, ndc_y * tan_half, -1.0f};
    return (ck_ray3){c->pos, ck_v3_norm(ck_quat_rotate_v3(q, dir_view))};
}

bool ck_cam3_world_to_screen(const ck_cam3 *c, ck_v3 world, ck_v2 viewport, ck_v2 *out_screen) {
    float nf = c->znear - c->zfar;
    if (c->aspect == 0.0f || nf == 0.0f) return false;
    ck_quat q = cam3_orient(c);
    ck_v3 vp = ck_quat_rotate_v3(ck_quat_conj(q), ck_v3_sub(world, c->pos));
    float w = -vp.z;
    if (w <= 1e-6f) return false;
    float inv_w = 1.0f / w;
    float ndc_z = (((c->zfar + c->znear) * vp.z + 2.0f * c->zfar * c->znear) / nf) * inv_w;
    if (ndc_z < -1.0f || ndc_z > 1.0f) return false;
    if (out_screen) {
        float f = 1.0f / ck_tanf(c->fov_y * 0.5f);
        float ndc_x = (vp.x * (f / c->aspect)) * inv_w;
        float ndc_y = (vp.y * f) * inv_w;
        out_screen->x = (ndc_x * 0.5f + 0.5f) * viewport.x;
        out_screen->y = (0.5f - ndc_y * 0.5f) * viewport.y;
    }
    return true;
}

ck_ray3 ck_cam3_pixel_ray(const ck_cam3 *c, ck_v2 pixel, ck_v2 viewport) {
    if (viewport.x <= 0.0f || viewport.y <= 0.0f) return (ck_ray3){c->pos, ck_cam3_forward(c)};
    float ndc_x = (pixel.x / viewport.x) * 2.0f - 1.0f;
    float ndc_y = 1.0f - (pixel.y / viewport.y) * 2.0f;
    return ck_cam3_screen_ray(c, ndc_x, ndc_y);
}
