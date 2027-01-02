/* ckg_input.c - button edges, coyote time, action buffer and stick deadzones. See ckg_input.h. */
#include "ckgame/ckg_input.h"

void ck_btn_update(ck_btn *b, bool is_down, float dt) {
    b->pressed = is_down && !b->down;
    b->released = !is_down && b->down;
    b->down = is_down;
    if (is_down) b->held_sec = b->pressed ? 0.0f : b->held_sec + (dt > 0.0f ? dt : 0.0f);
    else b->held_sec = 0.0f;
}

void ck_coyote_update(ck_coyote *c, bool grounded, float dt) {
    if (grounded) c->left = c->window;
    else if (c->left > 0.0f && dt > 0.0f) c->left = c->left > dt ? c->left - dt : 0.0f;
}

void ck_input_buf_update(ck_input_buf *b, float dt) {
    if (b->left > 0.0f && dt > 0.0f) b->left = b->left > dt ? b->left - dt : 0.0f;
}

bool ck_input_buf_consume(ck_input_buf *b) {
    if (b->left <= 0.0f) return false;
    b->left = 0.0f;
    return true;
}

static float deadzone_1d(float v, float inner, float outer) {
    float a = ck_fabsf(v);
    if (a <= inner) return 0.0f;
    if (outer <= inner) return v < 0.0f ? -1.0f : 1.0f;
    float t = ck_clamp01f((a - inner) / (outer - inner));
    return v < 0.0f ? -t : t;
}

ck_v2 ck_deadzone_radial(ck_v2 raw, float inner, float outer) {
    float len = ck_v2_len(raw);
    if (len <= inner || len <= 0.0f) return (ck_v2){0, 0};
    float scale = outer <= inner ? 1.0f : ck_clamp01f((len - inner) / (outer - inner));
    return ck_v2_scale(raw, scale / len);
}

ck_v2 ck_deadzone_axial(ck_v2 raw, float inner, float outer) {
    ck_v2 v = {deadzone_1d(raw.x, inner, outer), deadzone_1d(raw.y, inner, outer)};
    return ck_v2_clamp_len(v, 1.0f);
}

ck_v2 ck_axis_2d_digital(bool neg_x, bool pos_x, bool neg_y, bool pos_y) {
    ck_v2 v = {ck_axis_digital(neg_x, pos_x), ck_axis_digital(neg_y, pos_y)};
    return ck_v2_norm(v);
}
