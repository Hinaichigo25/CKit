#include "ctest.h"
#include "ckgame.h"

CTEST_SUITE("ckg_time") {
    CTEST("fixed-timestep loop, clamp, time_scale and hitstop") {
        ck_loop l = ck_loop_init(1.0 / 60.0, 0.25);
        ck_loop_tick(&l, 0.05); /* 3 steps at 60Hz */
        int steps = 0;
        while (ck_loop_step(&l)) steps++;
        CHECK_EQ_INT(steps, 3);
        CHECK_EQ_INT(l.tick_count, 3);
        CHECK(l.alpha >= 0.0 && l.alpha < 1.0);

        /* Spiral of death clamp: 10s hitch clamped to 0.25s = 15 steps */
        ck_loop l2 = ck_loop_init(1.0 / 60.0, 0.25);
        ck_loop_tick(&l2, 10.0);
        steps = 0;
        while (ck_loop_step(&l2)) steps++;
        CHECK_EQ_INT(steps, 15);

        /* Hitstop freezes simulation */
        ck_loop_hitstop(&l2, 0.1);
        ck_loop_tick(&l2, 0.05);
        CHECK(!ck_loop_step(&l2));
        ck_loop_tick(&l2, 0.10); /* consumes remaining 0.05 hitstop + 0.05 sim -> 3 steps */
        steps = 0;
        while (ck_loop_step(&l2)) steps++;
        CHECK_EQ_INT(steps, 3);
    }

    CTEST("countdown timers (one-shot and repeating)") {
        ck_timer t = ck_timer_make(0.5f, false);
        CHECK_EQ_INT(ck_timer_update(&t, 0.25f), 0);
        CHECK_NEAR(ck_timer_progress(&t), 0.5f, 1e-5f);
        CHECK(!ck_timer_done(&t));
        CHECK_EQ_INT(ck_timer_update(&t, 0.30f), 1);
        CHECK(ck_timer_done(&t));
        CHECK_EQ_INT(ck_timer_update(&t, 1.0f), 0);

        ck_timer rep = ck_timer_make(0.2f, true);
        CHECK_EQ_INT(ck_timer_update(&rep, 0.55f), 2);
        CHECK_NEAR(rep.elapsed, 0.15f, 1e-4f);
    }

    CTEST("all 30 Penner easing curves endpoints and continuity") {
        for (int c = 0; c < CK_EASE_COUNT; c++) {
            CHECK_NEAR(ck_ease_eval((ck_ease)c, 0.0f), 0.0f, 1e-5f);
            CHECK_NEAR(ck_ease_eval((ck_ease)c, 1.0f), 1.0f, 1e-5f);
            float mid = ck_ease_eval((ck_ease)c, 0.5f);
            CHECK(mid > -0.5f && mid < 1.5f);
        }
        CHECK_NEAR(ck_ease_eval(CK_EASE_IN_QUAD, 0.5f), 0.25f, 1e-5f);
        CHECK_NEAR(ck_ease_eval(CK_EASE_OUT_QUAD, 0.5f), 0.75f, 1e-5f);
        CHECK(ck_ease_eval(CK_EASE_OUT_BACK, 0.5f) > 0.5f);
    }

    CTEST("damped springs converge and stay stable under huge dt") {
        ck_spring s = {0, 0};
        for (int i = 0; i < 120; i++) ck_spring_step(&s, 10.0f, 3.0f, 1.0f, 1.0f / 60.0f);
        CHECK_NEAR(s.pos, 10.0f, 0.05f);

        /* Huge dt must not explode */
        ck_spring s2 = {0, 100.0f};
        ck_spring_step(&s2, 5.0f, 4.0f, 0.7f, 10.0f);
        CHECK(s2.pos > -100.0f && s2.pos < 100.0f && s2.pos == s2.pos);

        ck_spring2 s2d = {{0, 0}, {0, 0}};
        ck_spring2_impulse(&s2d, (ck_v2){50, -50});
        for (int i = 0; i < 180; i++) ck_spring2_step(&s2d, (ck_v2){3, 4}, 3.0f, 0.8f, 1.0f / 60.0f);
        CHECK(ck_v2_near(s2d.pos, (ck_v2){3, 4}, 0.05f));
    }

    CTEST("2D camera Y-down, Y-up, bounds, shake and round-trip") {
        ck_cam2 cam = ck_cam2_init(800, 600);
        cam.pos = (ck_v2){100, 200};
        cam.zoom = 2.0f;
        cam.rotation = 0.35f;
        ck_v2 w = {145.0f, 180.0f};
        ck_v2 sc = ck_cam2_world_to_screen(&cam, w);
        CHECK(ck_v2_near(ck_cam2_screen_to_world(&cam, sc), w, 1e-3f));

        /* Y-up toggle: moving +Y in world moves UP (smaller screen.y) */
        ck_cam2 yup = ck_cam2_init(800, 600);
        yup.y_up = true;
        ck_v2 up_sc = ck_cam2_world_to_screen(&yup, (ck_v2){0, 50});
        CHECK_NEAR(up_sc.x, 400.0f, 1e-4f);
        CHECK_NEAR(up_sc.y, 250.0f, 1e-4f);
        CHECK(ck_v2_near(ck_cam2_screen_to_world(&yup, up_sc), (ck_v2){0, 50}, 1e-3f));

        /* Bounds clamping & trauma decay */
        cam.rotation = 0.0f;
        cam.zoom = 1.0f;
        cam.has_bounds = true;
        cam.bounds = ck_rect_xywh(0, 0, 2000, 1000);
        cam.pos = (ck_v2){10, 10};
        ck_cam2_shake(&cam, 0.8f);
        ck_cam2_update(&cam, 0.016f);
        CHECK_NEAR(cam.pos.x, 400.0f, 1e-4f);
        CHECK_NEAR(cam.pos.y, 300.0f, 1e-4f);
        CHECK(cam.trauma > 0.0f && cam.trauma < 0.8f);
        for (int i = 0; i < 60; i++) ck_cam2_update(&cam, 0.05f);
        CHECK_NEAR(cam.trauma, 0.0f, 1e-6f);

        /* Matrix / world_to_screen / screen_to_world agreement under rotation + shake for BOTH y_up=false and y_up=true */
        for (int mode = 0; mode < 2; mode++) {
            ck_cam2 c = ck_cam2_init(1280.0f, 720.0f);
            c.y_up = (mode == 1);
            c.pos = (ck_v2){320.0f, -140.0f};
            c.zoom = 1.75f;
            c.rotation = 0.62f;
            c.shake_offset = (ck_v2){4.5f, -3.25f};
            c.shake_angle = -0.04f;

            ck_m4 m_no = ck_cam2_matrix(&c);
            ck_m4 m_zo = ck_cam2_matrix_zo(&c);
            ck_v2 pts[3] = {{320.0f, -140.0f}, {410.0f, -90.0f}, {200.0f, -250.0f}};
            for (int i = 0; i < 3; i++) {
                ck_v2 sc = ck_cam2_world_to_screen(&c, pts[i]);
                CHECK(ck_v2_near(ck_cam2_screen_to_world(&c, sc), pts[i], 1e-3f));

                ck_v3 ndc = ck_m4_mul_point(m_no, (ck_v3){pts[i].x, pts[i].y, 0.0f});
                ck_v2 sc_from_mat = {
                    (ndc.x * 0.5f + 0.5f) * c.viewport.x,
                    (0.5f - ndc.y * 0.5f) * c.viewport.y,
                };
                CHECK(ck_v2_near(sc, sc_from_mat, 1e-3f));

                /* _zo matrix has identical XY and maps Z in [0, 1] */
                ck_v3 ndc_zo = ck_m4_mul_point(m_zo, (ck_v3){pts[i].x, pts[i].y, 0.0f});
                CHECK_NEAR(ndc_zo.x, ndc.x, 1e-5f);
                CHECK_NEAR(ndc_zo.y, ndc.y, 1e-5f);
                CHECK(ndc_zo.z >= 0.0f && ndc_zo.z <= 1.0f);
            }
        }
    }

    CTEST("3D camera basis, look_at, world_to_screen and pixel picking ray (TrashfallC pattern)") {
        ck_cam3 cam = ck_cam3_init(16.0f / 9.0f);
        cam.pos = (ck_v3){0, 2, 10};
        ck_cam3_look_at(&cam, (ck_v3){0, 2, 0});
        CHECK(ck_v3_near(ck_cam3_forward(&cam), (ck_v3){0, 0, -1}, 1e-4f));
        CHECK(ck_v3_near(ck_cam3_right(&cam), (ck_v3){1, 0, 0}, 1e-4f));
        CHECK(ck_v3_near(ck_cam3_up(&cam), (ck_v3){0, 1, 0}, 1e-4f));

        ck_ray3 center = ck_cam3_screen_ray(&cam, 0.0f, 0.0f);
        CHECK(ck_v3_near(center.origin, cam.pos, 1e-5f));
        CHECK(ck_v3_near(center.dir, (ck_v3){0, 0, -1}, 1e-4f));

        /* Picking ray at top-right points +X, +Y, -Z */
        ck_ray3 tr = ck_cam3_screen_ray(&cam, 0.5f, 0.5f);
        CHECK(tr.dir.x > 0.1f && tr.dir.y > 0.1f && tr.dir.z < -0.5f);

        /* TrashfallC RTS camera: elevated angled view projecting unit HUD markers & picking units back */
        ck_v2 vp = {1920.0f, 1080.0f};
        ck_cam3 rts = ck_cam3_init(vp.x / vp.y);
        rts.pos = (ck_v3){20.0f, 35.0f, 45.0f};
        ck_cam3_look_at(&rts, (ck_v3){20.0f, 0.0f, 15.0f});

        /* Behind camera & outside [znear, zfar] return false */
        ck_v2 dummy = {0};
        CHECK(!ck_cam3_world_to_screen(&rts, (ck_v3){20.0f, 50.0f, 80.0f}, vp, &dummy));
        CHECK(!ck_cam3_world_to_screen(&rts, (ck_v3){20.0f, -2000.0f, -2000.0f}, vp, &dummy));

        /* Project multiple 3D unit positions to HUD screen coords, then cast pixel pick rays back */
        ck_v3 units[3] = {{20.0f, 0.0f, 15.0f}, {12.0f, 1.5f, 10.0f}, {28.0f, 0.5f, 22.0f}};
        for (int i = 0; i < 3; i++) {
            ck_v2 hud_px = {0};
            CHECK(ck_cam3_world_to_screen(&rts, units[i], vp, &hud_px));
            CHECK(hud_px.x > 0.0f && hud_px.x < vp.x && hud_px.y > 0.0f && hud_px.y < vp.y);

            ck_ray3 pick = ck_cam3_pixel_ray(&rts, hud_px, vp);
            /* Ray must hit a small bounding sphere centered on the unit */
            ck_ray_hit3 hit = ck_ray3_sphere(pick, (ck_sphere){units[i], 0.05f}, 200.0f);
            CHECK(hit.hit);
            /* And distance from unit to ray must be near zero */
            ck_v3 to_u = ck_v3_sub(units[i], pick.origin);
            float proj = ck_v3_dot(to_u, pick.dir);
            ck_v3 closest = ck_v3_add(pick.origin, ck_v3_scale(pick.dir, proj));
            CHECK(ck_v3_near(closest, units[i], 1e-3f));
        }

        /* Center of viewport maps to camera forward */
        ck_v2 center_px = {0};
        CHECK(ck_cam3_world_to_screen(&rts, (ck_v3){20.0f, 0.0f, 15.0f}, vp, &center_px));
        CHECK(ck_v2_near(center_px, (ck_v2){960.0f, 540.0f}, 1e-2f));
    }
}

CTEST_MAIN()
