/* ckg_time.h - fixed-timestep game loop, timers, 30 Penner easing curves, damped springs, and 2D/3D cameras
   with trauma-based screen shake. Part of ckit::game. */
#ifndef CKIT_CKG_TIME_H
#define CKIT_CKG_TIME_H

#include "ckgame/ckg_col.h"

/* ================================ fixed-timestep loop ================================
       ck_loop loop = ck_loop_init(1.0 / 60.0, 0.25);
       while (running) {
           ck_loop_tick(&loop, real_dt);
           while (ck_loop_step(&loop)) update((float)loop.fixed_dt);
           render((float)loop.alpha);
       } */

typedef struct {
    double fixed_dt;     /* simulation step, e.g. 1.0 / 60.0 */
    double max_frame_dt; /* clamp to prevent spiral of death, e.g. 0.25 */
    double time_scale;   /* 1.0 normal, 0.5 slow-mo, 0.0 paused */
    double hitstop;      /* remaining freeze-frame seconds (real time) */
    double accum;
    double alpha;        /* [0, 1) interpolation factor for rendering */
    double sim_time;     /* total simulated seconds */
    uint64_t tick_count; /* total fixed steps executed */
    /* Smoothed FPS & frame time */
    double frame_ms;
    double fps;
} ck_loop;

ck_loop ck_loop_init(double fixed_dt, double max_frame_dt);
void ck_loop_tick(ck_loop *l, double real_dt);
bool ck_loop_step(ck_loop *l);
void ck_loop_hitstop(ck_loop *l, double seconds);

/* ================================ countdown timer ================================ */

typedef struct {
    float duration;
    float elapsed;
    bool repeat;
    bool active;
} ck_timer;

static inline ck_timer ck_timer_make(float duration, bool repeat) {
    return (ck_timer){duration, 0.0f, repeat, duration > 0.0f};
}
void ck_timer_start(ck_timer *t, float duration, bool repeat);
void ck_timer_reset(ck_timer *t);
/* Advances timer by dt. Returns number of times it fired (0 or 1 for one-shot; >= 0 for repeating). */
int ck_timer_update(ck_timer *t, float dt);
static inline bool ck_timer_done(const ck_timer *t) { return !t->active && t->duration > 0.0f && t->elapsed >= t->duration; }
static inline float ck_timer_remaining(const ck_timer *t) { return t->duration > t->elapsed ? t->duration - t->elapsed : 0.0f; }
static inline float ck_timer_progress(const ck_timer *t) {
    return t->duration > 0.0f ? ck_clamp01f(t->elapsed / t->duration) : 1.0f;
}

/* ================================ 30 Penner easing curves ================================ */

typedef enum {
    CK_EASE_LINEAR = 0,
    CK_EASE_IN_QUAD,
    CK_EASE_OUT_QUAD,
    CK_EASE_IN_OUT_QUAD,
    CK_EASE_IN_CUBIC,
    CK_EASE_OUT_CUBIC,
    CK_EASE_IN_OUT_CUBIC,
    CK_EASE_IN_QUART,
    CK_EASE_OUT_QUART,
    CK_EASE_IN_OUT_QUART,
    CK_EASE_IN_QUINT,
    CK_EASE_OUT_QUINT,
    CK_EASE_IN_OUT_QUINT,
    CK_EASE_IN_SINE,
    CK_EASE_OUT_SINE,
    CK_EASE_IN_OUT_SINE,
    CK_EASE_IN_EXPO,
    CK_EASE_OUT_EXPO,
    CK_EASE_IN_OUT_EXPO,
    CK_EASE_IN_CIRC,
    CK_EASE_OUT_CIRC,
    CK_EASE_IN_OUT_CIRC,
    CK_EASE_IN_BACK,
    CK_EASE_OUT_BACK,
    CK_EASE_IN_OUT_BACK,
    CK_EASE_IN_ELASTIC,
    CK_EASE_OUT_ELASTIC,
    CK_EASE_IN_OUT_ELASTIC,
    CK_EASE_IN_BOUNCE,
    CK_EASE_OUT_BOUNCE,
    CK_EASE_IN_OUT_BOUNCE,
    CK_EASE_COUNT
} ck_ease;

/* Evaluates easing curve for t clamped to [0, 1]. Output is 0 at t=0 and 1 at t=1 (Back/Elastic overshoot slightly). */
float ck_ease_eval(ck_ease curve, float t);

/* ================================ damped harmonic springs ================================
   Unconditionally stable implicit step: never explodes even on large dt spikes.
   damping_ratio: < 1 bouncy (underdamped), == 1 crisp no-overshoot (critically damped), > 1 sluggish (overdamped). */

typedef struct {
    float pos, vel;
} ck_spring;

typedef struct {
    ck_v2 pos, vel;
} ck_spring2;

typedef struct {
    ck_v3 pos, vel;
} ck_spring3;

void ck_spring_step(ck_spring *s, float target, float freq_hz, float damping_ratio, float dt);
void ck_spring2_step(ck_spring2 *s, ck_v2 target, float freq_hz, float damping_ratio, float dt);
void ck_spring3_step(ck_spring3 *s, ck_v3 target, float freq_hz, float damping_ratio, float dt);
static inline void ck_spring_impulse(ck_spring *s, float dv) { s->vel += dv; }
static inline void ck_spring2_impulse(ck_spring2 *s, ck_v2 dv) { s->vel = ck_v2_add(s->vel, dv); }
static inline void ck_spring3_impulse(ck_spring3 *s, ck_v3 dv) { s->vel = ck_v3_add(s->vel, dv); }

/* ================================ 2D camera ================================
   Defaults to Y-down screen/tilemap space (y_up = false); set y_up = true for Y-up 2D OpenGL worlds. */

typedef struct {
    ck_v2 pos;      /* world point at center of viewport */
    float zoom;     /* 1.0 = 1 world unit per pixel */
    float rotation; /* radians */
    ck_v2 viewport; /* screen width, height in pixels */
    bool y_up;      /* false = Y-down (default), true = Y-up */
    bool has_bounds;
    ck_rect bounds; /* world bounds to clamp camera view within */

    /* Trauma-based screen shake */
    float trauma;           /* [0, 1]; shake scales with trauma^2 */
    float trauma_decay;     /* per second, default 1.5 */
    float max_shake_offset; /* world units / pixels, default 16 */
    float max_shake_angle;  /* radians, default 0.05 */
    float shake_time;
    ck_v2 shake_offset;
    float shake_angle;
} ck_cam2;

ck_cam2 ck_cam2_init(float viewport_w, float viewport_h);
void ck_cam2_follow(ck_cam2 *c, ck_v2 target, float half_life, float dt);
void ck_cam2_shake(ck_cam2 *c, float add_trauma);
void ck_cam2_update(ck_cam2 *c, float dt); /* updates trauma decay/shake and applies bounds */
ck_v2 ck_cam2_world_to_screen(const ck_cam2 *c, ck_v2 world);
ck_v2 ck_cam2_screen_to_world(const ck_cam2 *c, ck_v2 screen);
/* Combined view-projection matrix mapping world coords to OpenGL NDC [-1, 1] (_no) or Vulkan/Metal [0, 1] (_zo). */
ck_m4 ck_cam2_matrix(const ck_cam2 *c);
ck_m4 ck_cam2_matrix_zo(const ck_cam2 *c);

/* ================================ 3D camera ================================ */

typedef struct {
    ck_v3 pos;
    float yaw;   /* radians, 0 faces -Z; positive turns left around +Y */
    float pitch; /* radians, clamped to (-pi/2, +pi/2) */
    float roll;  /* radians */
    float fov_y; /* vertical field of view in radians, default pi/3 (60 deg) */
    float aspect;
    float znear, zfar;

    float trauma;
    float trauma_decay;
    float max_shake_angle;
    float shake_time;
    ck_v3 shake_euler; /* pitch, yaw, roll shake offsets */
} ck_cam3;

ck_cam3 ck_cam3_init(float aspect);
ck_v3 ck_cam3_forward(const ck_cam3 *c);
ck_v3 ck_cam3_right(const ck_cam3 *c);
ck_v3 ck_cam3_up(const ck_cam3 *c);
void ck_cam3_look_at(ck_cam3 *c, ck_v3 target);
void ck_cam3_shake(ck_cam3 *c, float add_trauma);
void ck_cam3_update(ck_cam3 *c, float dt);
ck_m4 ck_cam3_view(const ck_cam3 *c);
ck_m4 ck_cam3_proj_no(const ck_cam3 *c); /* OpenGL [-1, 1] Z */
ck_m4 ck_cam3_proj_zo(const ck_cam3 *c); /* Vulkan/Metal [0, 1] Z */
/* Picking ray from normalized device coords ndc_x, ndc_y in [-1, 1] (ndc_y = +1 is top of screen). */
ck_ray3 ck_cam3_screen_ray(const ck_cam3 *c, float ndc_x, float ndc_y);
/* Projects 3D world point to Y-down viewport pixel coordinates. Returns false if behind camera or outside [znear, zfar]. */
bool ck_cam3_world_to_screen(const ck_cam3 *c, ck_v3 world, ck_v2 viewport, ck_v2 *out_screen);
/* Picking ray from Y-down viewport pixel coordinates (0, 0 = top-left; viewport.x, viewport.y = bottom-right). */
ck_ray3 ck_cam3_pixel_ray(const ck_cam3 *c, ck_v2 pixel, ck_v2 viewport);

#endif
