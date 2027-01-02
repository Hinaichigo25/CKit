#include "ctest.h"
#include "ckgame.h"

CTEST_SUITE("ckg_input") {
    CTEST("button edge transitions and hold time") {
        ck_btn b = {0};
        ck_btn_update(&b, false, 0.016f);
        CHECK(!b.down && !b.pressed && !b.released && b.held_sec == 0.0f);

        ck_btn_update(&b, true, 0.016f);
        CHECK(b.down && b.pressed && !b.released && b.held_sec == 0.0f);

        ck_btn_update(&b, true, 0.05f);
        CHECK(b.down && !b.pressed && !b.released);
        CHECK_NEAR(b.held_sec, 0.05f, 1e-5f);

        ck_btn_update(&b, false, 0.016f);
        CHECK(!b.down && !b.pressed && b.released && b.held_sec == 0.0f);

        ck_btn_update(&b, false, 0.016f);
        CHECK(!b.down && !b.pressed && !b.released);
    }

    CTEST("coyote time and jump buffer") {
        ck_coyote coy = ck_coyote_init(0.12f);
        ck_coyote_update(&coy, true, 0.016f);
        CHECK(ck_coyote_ok(&coy));
        ck_coyote_update(&coy, false, 0.06f);
        CHECK(ck_coyote_ok(&coy));
        ck_coyote_update(&coy, false, 0.07f);
        CHECK(!ck_coyote_ok(&coy));

        ck_coyote_update(&coy, true, 0.016f);
        ck_coyote_consume(&coy);
        CHECK(!ck_coyote_ok(&coy));

        ck_input_buf buf = ck_input_buf_init(0.10f);
        CHECK(!ck_input_buf_ready(&buf) && !ck_input_buf_consume(&buf));
        ck_input_buf_press(&buf);
        ck_input_buf_update(&buf, 0.05f);
        CHECK(ck_input_buf_ready(&buf));
        CHECK(ck_input_buf_consume(&buf));
        CHECK(!ck_input_buf_ready(&buf) && !ck_input_buf_consume(&buf));
    }

    CTEST("radial/axial deadzones and digital axes") {
        CHECK(ck_v2_near(ck_deadzone_radial((ck_v2){0.1f, 0.1f}, 0.2f, 0.9f), (ck_v2){0, 0}, 1e-6f));
        ck_v2 mid = ck_deadzone_radial((ck_v2){0.55f, 0.0f}, 0.2f, 0.9f);
        CHECK_NEAR(mid.x, 0.5f, 1e-5f);
        CHECK_NEAR(mid.y, 0.0f, 1e-5f);
        ck_v2 full = ck_deadzone_radial((ck_v2){1.0f, 1.0f}, 0.2f, 0.9f);
        CHECK_NEAR(ck_v2_len(full), 1.0f, 1e-5f);

        ck_v2 ax = ck_deadzone_axial((ck_v2){0.15f, 0.55f}, 0.2f, 0.9f);
        CHECK_NEAR(ax.x, 0.0f, 1e-5f);
        CHECK_NEAR(ax.y, 0.5f, 1e-5f);

        CHECK_NEAR(ck_axis_digital(true, false), -1.0f, 1e-6f);
        CHECK_NEAR(ck_axis_digital(true, true), 0.0f, 1e-6f);
        ck_v2 diag = ck_axis_2d_digital(false, true, true, false);
        CHECK_NEAR(ck_v2_len(diag), 1.0f, 1e-5f);
        CHECK(diag.x > 0.7f && diag.y < -0.7f);
    }
}

CTEST_MAIN()
