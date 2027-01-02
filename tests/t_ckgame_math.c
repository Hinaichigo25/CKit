#include "ctest.h"
#include "ckgame.h"

CTEST_SUITE("ckg_math") {
    CTEST("v2 operations and zero safety") {
        ck_v2 a = {3.0f, 4.0f}, b = {1.0f, -2.0f};
        CHECK_NEAR(ck_v2_len(a), 5.0f, 1e-5f);
        CHECK(ck_v2_near(ck_v2_norm(a), (ck_v2){0.6f, 0.8f}, 1e-5f));
        CHECK(ck_v2_near(ck_v2_norm((ck_v2){0, 0}), (ck_v2){0, 0}, 1e-6f));
        CHECK_NEAR(ck_v2_dot(a, b), -5.0f, 1e-5f);
        CHECK_NEAR(ck_v2_cross(a, b), -10.0f, 1e-5f);
        CHECK(ck_v2_near(ck_v2_rotate((ck_v2){1, 0}, (float)(CK_PI * 0.5)), (ck_v2){0, 1}, 1e-5f));
        CHECK(ck_v2_near(ck_v2_reflect((ck_v2){1, -1}, (ck_v2){0, 1}), (ck_v2){1, 1}, 1e-5f));
        CHECK(ck_v2_near(ck_v2_clamp_len((ck_v2){6, 8}, 5.0f), (ck_v2){3, 4}, 1e-5f));
        CHECK(ck_v2_near(ck_v2_move_towards((ck_v2){0, 0}, (ck_v2){3, 4}, 2.5f), (ck_v2){1.5f, 2.0f}, 1e-5f));
        CHECK(ck_v2_near(ck_v2_move_towards((ck_v2){0, 0}, (ck_v2){3, 4}, 10.0f), (ck_v2){3, 4}, 1e-5f));
        CHECK_NEAR(ck_v2_angle(ck_v2_from_angle(1.23f)), 1.23f, 1e-5f);
    }

    CTEST("v3 and iv2/iv3 operations") {
        ck_v3 x = {1, 0, 0}, y = {0, 1, 0};
        CHECK(ck_v3_near(ck_v3_cross(x, y), (ck_v3){0, 0, 1}, 1e-6f));
        CHECK(ck_v3_near(ck_v3_norm((ck_v3){0, 0, 0}), (ck_v3){0, 0, 0}, 1e-6f));
        CHECK(ck_v3_near(ck_v3_project((ck_v3){3, 4, 5}, (ck_v3){0, 2, 0}), (ck_v3){0, 4, 0}, 1e-5f));
        CHECK_EQ_INT(ck_iv2_manhattan((ck_iv2){-2, 5}, (ck_iv2){3, 1}), 9);
        CHECK_EQ_INT(ck_iv2_chebyshev((ck_iv2){-2, 5}, (ck_iv2){3, 1}), 5);
        CHECK(ck_iv2_eq(ck_iv2_from_v2((ck_v2){-0.2f, 2.9f}), (ck_iv2){-1, 2}));
        CHECK_EQ_INT(ck_iv3_manhattan((ck_iv3){1, -2, 3}, (ck_iv3){-1, 2, 0}), 9);
    }

    CTEST("quaternions and euler/matrix equivalence") {
        ck_quat q = ck_quat_from_axis_angle((ck_v3){0, 1, 0}, (float)(CK_PI * 0.5));
        ck_v3 r = ck_quat_rotate_v3(q, (ck_v3){0, 0, -1});
        CHECK(ck_v3_near(r, (ck_v3){-1, 0, 0}, 1e-5f));

        ck_m4 m = ck_m4_from_quat(q);
        CHECK(ck_v3_near(ck_m4_mul_dir(m, (ck_v3){0, 0, -1}), r, 1e-5f));
        ck_quat q2 = ck_quat_from_m4(m);
        CHECK(ck_v3_near(ck_quat_rotate_v3(q2, (ck_v3){1, 2, 3}), ck_quat_rotate_v3(q, (ck_v3){1, 2, 3}), 1e-4f));

        ck_quat qe = ck_quat_from_euler(0.3f, -0.7f, 0.2f);
        ck_v3 e = ck_quat_to_euler(qe);
        CHECK_NEAR(e.x, 0.3f, 1e-4f);
        CHECK_NEAR(e.y, -0.7f, 1e-4f);
        CHECK_NEAR(e.z, 0.2f, 1e-4f);

        /* slerp midpoint between 0 and 90 deg around Z should be 45 deg */
        ck_quat qa = ck_quat_id();
        ck_quat qb = ck_quat_from_axis_angle((ck_v3){0, 0, 1}, (float)(CK_PI * 0.5));
        ck_quat mid = ck_quat_slerp(qa, qb, 0.5f);
        ck_v3 v = ck_quat_rotate_v3(mid, (ck_v3){1, 0, 0});
        float s45 = (float)(CK_SQRT2 * 0.5);
        CHECK(ck_v3_near(v, (ck_v3){s45, s45, 0}, 1e-5f));
    }

    CTEST("mat4 TRS, inverse and projections") {
        ck_quat rot = ck_quat_from_axis_angle((ck_v3){1, 2, 3}, 1.1f);
        ck_m4 trs = ck_m4_trs((ck_v3){10, -5, 2.5f}, rot, (ck_v3){2, 3, 0.5f});
        bool ok = false;
        ck_m4 inv = ck_m4_inverse(trs, &ok);
        CHECK(ok);
        ck_v3 p = {4.0f, -1.5f, 7.25f};
        ck_v3 back = ck_m4_mul_point(inv, ck_m4_mul_point(trs, p));
        CHECK(ck_v3_near(back, p, 1e-4f));

        /* singular matrix */
        ck_m4 zero = {0};
        ck_m4 zinv = ck_m4_inverse(zero, &ok);
        CHECK(!ok && zinv.m[0] == 1.0f && zinv.m[15] == 1.0f);

        /* perspective depth mapping */
        ck_m4 p_no = ck_m4_perspective_no((float)(CK_PI * 0.5), 1.0f, 1.0f, 101.0f);
        ck_v3 near_ndc = ck_m4_mul_point(p_no, (ck_v3){0, 0, -1.0f});
        ck_v3 far_ndc = ck_m4_mul_point(p_no, (ck_v3){0, 0, -101.0f});
        CHECK_NEAR(near_ndc.z, -1.0f, 1e-4f);
        CHECK_NEAR(far_ndc.z, 1.0f, 1e-4f);

        ck_m4 p_zo = ck_m4_perspective_zo((float)(CK_PI * 0.5), 1.0f, 1.0f, 101.0f);
        CHECK_NEAR(ck_m4_mul_point(p_zo, (ck_v3){0, 0, -1.0f}).z, 0.0f, 1e-4f);
        CHECK_NEAR(ck_m4_mul_point(p_zo, (ck_v3){0, 0, -101.0f}).z, 1.0f, 1e-4f);

        /* look_at maps target onto -Z */
        ck_m4 view = ck_m4_look_at((ck_v3){0, 0, 5}, (ck_v3){0, 0, 0}, (ck_v3){0, 1, 0});
        CHECK(ck_v3_near(ck_m4_mul_point(view, (ck_v3){0, 0, 0}), (ck_v3){0, 0, -5}, 1e-5f));
    }

    CTEST("color hex, HSV, HSL and sRGB round-trips") {
        ck_color c = ck_color_from_hex(0x336699CCu);
        CHECK(ck_color_to_hex(c) == 0x336699CCu);

        float h, s, v, l;
        ck_color_to_hsv(c, &h, &s, &v);
        ck_color c2 = ck_color_from_hsv(h, s, v, c.a);
        CHECK_NEAR(c.r, c2.r, 1e-4f);
        CHECK_NEAR(c.g, c2.g, 1e-4f);
        CHECK_NEAR(c.b, c2.b, 1e-4f);

        ck_color_to_hsl(c, &h, &s, &l);
        ck_color c3 = ck_color_from_hsl(h, s, l, c.a);
        CHECK_NEAR(c.r, c3.r, 1e-4f);
        CHECK_NEAR(c.g, c3.g, 1e-4f);
        CHECK_NEAR(c.b, c3.b, 1e-4f);

        ck_color lin = ck_color_to_linear(c);
        ck_color back = ck_color_to_srgb(lin);
        CHECK_NEAR(c.r, back.r, 1e-4f);
        CHECK_NEAR(c.g, back.g, 1e-4f);
        CHECK_NEAR(c.b, back.b, 1e-4f);

        /* ABGR8 (0xAABBGGRR little-endian RGBA8 pixel pack, e.g. GameDesign software buffers) */
        uint32_t abgr = ck_color_to_abgr(c);
        CHECK(abgr == 0xCC996633u);
        ck_color c_abgr = ck_color_from_abgr(abgr);
        CHECK(ck_color_to_hex(c_abgr) == 0x336699CCu);
        CHECK_NEAR(c_abgr.r, c.r, 1e-6f);
        CHECK_NEAR(c_abgr.g, c.g, 1e-6f);
        CHECK_NEAR(c_abgr.b, c.b, 1e-6f);
        CHECK_NEAR(c_abgr.a, c.a, 1e-6f);
        /* Clamping out-of-range HDR floats into ABGR8 */
        CHECK(ck_color_to_abgr(ck_color_make(2.0f, -0.5f, 1.0f, 0.0f)) == 0x00FF00FFu);
    }
}

CTEST_MAIN()
