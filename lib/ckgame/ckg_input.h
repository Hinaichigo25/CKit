/* ckg_input.h - renderer/backend-agnostic input helpers: button edges, coyote time, action buffering,
   stick deadzones and virtual axes. Part of ckit::game. */
#ifndef CKIT_CKG_INPUT_H
#define CKIT_CKG_INPUT_H

#include "ckgame/ckg_math.h"

/* ================================ digital button ================================ */

typedef struct {
    bool down;
    bool pressed;   /* true only on the frame it went from up -> down */
    bool released;  /* true only on the frame it went from down -> up */
    float held_sec; /* continuous seconds held down */
} ck_btn;

void ck_btn_update(ck_btn *b, bool is_down, float dt);

/* ================================ coyote time ================================
   Allows jumping for a short grace window after walking off a ledge. */

typedef struct {
    float window; /* grace period in seconds, e.g. 0.12f */
    float left;
} ck_coyote;

static inline ck_coyote ck_coyote_init(float window_sec) { return (ck_coyote){window_sec, 0.0f}; }
void ck_coyote_update(ck_coyote *c, bool grounded, float dt);
static inline bool ck_coyote_ok(const ck_coyote *c) { return c->left > 0.0f; }
static inline void ck_coyote_consume(ck_coyote *c) { c->left = 0.0f; }

/* ================================ action / jump buffer ================================
   Remembers a button press for a short window so pressing jump slightly before landing still triggers. */

typedef struct {
    float window; /* buffer period in seconds, e.g. 0.12f */
    float left;
} ck_input_buf;

static inline ck_input_buf ck_input_buf_init(float window_sec) { return (ck_input_buf){window_sec, 0.0f}; }
static inline void ck_input_buf_press(ck_input_buf *b) { b->left = b->window; }
void ck_input_buf_update(ck_input_buf *b, float dt);
static inline bool ck_input_buf_ready(const ck_input_buf *b) { return b->left > 0.0f; }
bool ck_input_buf_consume(ck_input_buf *b);

/* ================================ sticks & virtual axes ================================ */

/* Radial deadzone: magnitudes <= inner become {0,0}; [inner, outer] smoothly remaps to [0, 1]; clamped to unit circle. */
ck_v2 ck_deadzone_radial(ck_v2 raw, float inner, float outer);
/* Axial deadzone: applies [inner, outer] independently to X and Y, then clamps length to 1. */
ck_v2 ck_deadzone_axial(ck_v2 raw, float inner, float outer);

static inline float ck_axis_digital(bool neg, bool pos) { return (float)((pos ? 1 : 0) - (neg ? 1 : 0)); }
/* Normalized 2D direction from digital keys (e.g. WASD/arrows). In Y-down space pass up as neg_y, down as pos_y. */
ck_v2 ck_axis_2d_digital(bool neg_x, bool pos_x, bool neg_y, bool pos_y);

#endif
