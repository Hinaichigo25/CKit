#include "ctest.h"
#include "ckgame.h"

#include <stdlib.h>

typedef struct {
    ck_iv2 cells[32];
    int n;
    int stop_at;
} test_line_log;

static bool test_line_visit(int x, int y, void *ctx) {
    test_line_log *log = ctx;
    if (log->n < 32) log->cells[log->n] = (ck_iv2){x, y};
    log->n++;
    if (log->stop_at > 0 && log->n >= log->stop_at) return false;
    return true;
}

typedef struct {
    const char *const *rows;
    int w, h;
} test_grid;

static bool test_grid_solid(int x, int y, void *ctx) {
    const test_grid *g = ctx;
    if (x < 0 || x >= g->w || y < 0 || y >= g->h) return true;
    return g->rows[y][x] == '#';
}

CTEST_SUITE("ckg_col") {
    CTEST("2D overlaps and MTV separation") {
        ck_rect a = ck_rect_xywh(0, 0, 10, 10);
        ck_rect b = ck_rect_xywh(8, 2, 10, 10);
        ck_hit2 h = ck_col_rect_rect(a, b);
        CHECK(h.hit && ck_v2_near(h.normal, (ck_v2){-1, 0}, 1e-5f));
        CHECK_NEAR(h.depth, 2.0f, 1e-5f);
        /* Moving A by normal * depth separates them */
        ck_v2 sep = ck_v2_scale(h.normal, h.depth + 0.001f);
        ck_rect a2 = {ck_v2_add(a.min, sep), ck_v2_add(a.max, sep)};
        CHECK(!ck_col_rect_rect(a2, b).hit);

        ck_circle c1 = {{0, 0}, 5}, c2 = {{6, 0}, 5};
        ck_hit2 hc = ck_col_circle_circle(c1, c2);
        CHECK(hc.hit && ck_v2_near(hc.normal, (ck_v2){-1, 0}, 1e-5f));
        CHECK_NEAR(hc.depth, 4.0f, 1e-5f);

        ck_circle c3 = {{9, 5}, 3};
        ck_hit2 hcr = ck_col_circle_rect(c3, a);
        CHECK(hcr.hit);
        c3.center = ck_v2_add(c3.center, ck_v2_scale(hcr.normal, hcr.depth + 0.01f));
        CHECK(!ck_overlaps_circle_rect(c3, a));

        /* circle center inside rect */
        ck_circle cin = {{5, 5}, 2};
        ck_hit2 hcin = ck_col_circle_rect(cin, a);
        CHECK(hcin.hit && hcin.depth > 5.0f);
        cin.center = ck_v2_add(cin.center, ck_v2_scale(hcin.normal, hcin.depth + 0.01f));
        CHECK(!ck_overlaps_circle_rect(cin, a));

        ck_capsule2 cap1 = {{0, 0}, {0, 10}, 2}, cap2 = {{3, 5}, {10, 5}, 2};
        CHECK(ck_col_capsule2_capsule2(cap1, cap2).hit);
        ck_v2 ip;
        CHECK(ck_col_seg2_seg2((ck_seg2){{0, 0}, {10, 10}}, (ck_seg2){{0, 10}, {10, 0}}, &ip));
        CHECK(ck_v2_near(ip, (ck_v2){5, 5}, 1e-5f));
    }

    CTEST("touching-boundary consistency: overlaps closed, col MTV strict") {
        /* 2D rect-rect touching at x = 10 */
        ck_rect r1 = ck_rect_xywh(0, 0, 10, 10);
        ck_rect r2 = ck_rect_xywh(10, 0, 10, 10);
        CHECK(ck_overlaps_rect_rect(r1, r2));
        CHECK(!ck_col_rect_rect(r1, r2).hit);

        /* 2D circle-circle touching at distance = r1 + r2 */
        ck_circle c1 = {{0, 0}, 5}, c2 = {{10, 0}, 5};
        CHECK(ck_overlaps_circle_circle(c1, c2));
        CHECK(!ck_col_circle_circle(c1, c2).hit);

        /* 2D circle-rect touching at x = 10 */
        ck_circle c3 = {{15, 5}, 5};
        CHECK(ck_overlaps_circle_rect(c3, r1));
        CHECK(!ck_col_circle_rect(c3, r1).hit);

        /* 3D box-box touching at x = 2 */
        ck_box b1 = ck_box_center((ck_v3){0, 0, 0}, (ck_v3){2, 2, 2});
        ck_box b2 = ck_box_center((ck_v3){2, 0, 0}, (ck_v3){2, 2, 2});
        CHECK(ck_overlaps_box_box(b1, b2));
        CHECK(!ck_col_box_box(b1, b2).hit);

        /* 3D sphere-sphere touching */
        ck_sphere s1 = {{0, 0, 0}, 2}, s2 = {{4, 0, 0}, 2};
        CHECK(ck_overlaps_sphere_sphere(s1, s2));
        CHECK(!ck_col_sphere_sphere(s1, s2).hit);

        /* 3D sphere-box touching at x = 1 */
        ck_sphere s3 = {{3, 0, 0}, 2};
        CHECK(ck_overlaps_sphere_box(s3, b1));
        CHECK(!ck_col_sphere_box(s3, b1).hit);
    }

    CTEST("2D raycasts and swept AABB") {
        ck_rect box = ck_rect_xywh(10, 0, 10, 10);
        ck_ray_hit2 hr = ck_ray2_rect((ck_ray2){{0, 5}, {1, 0}}, box, 100.0f);
        CHECK(hr.hit && ck_v2_near(hr.point, (ck_v2){10, 5}, 1e-5f) && ck_v2_near(hr.normal, (ck_v2){-1, 0}, 1e-5f));
        CHECK_NEAR(hr.t, 10.0f, 1e-5f);
        CHECK(!ck_ray2_rect((ck_ray2){{0, 5}, {1, 0}}, box, 5.0f).hit);

        ck_ray_hit2 hc = ck_ray2_circle((ck_ray2){{0, 0}, {1, 0}}, (ck_circle){{10, 0}, 2}, 100.0f);
        CHECK(hc.hit && ck_v2_near(hc.point, (ck_v2){8, 0}, 1e-5f));

        ck_ray_hit2 hs = ck_ray2_seg2((ck_ray2){{0, 5}, {1, 0}}, (ck_seg2){{6, 0}, {6, 10}}, 100.0f);
        CHECK(hs.hit && ck_v2_near(hs.point, (ck_v2){6, 5}, 1e-5f));

        /* Swept AABB: 2x2 box moving right by +20 hits wall at x=10 when center reaches x=9 -> t = (9-1)/20 = 0.4 */
        ck_rect player = ck_rect_xywh(0, 4, 2, 2);
        ck_ray_hit2 sw = ck_sweep_rect(player, (ck_v2){20, 0}, box);
        CHECK(sw.hit && ck_v2_near(sw.normal, (ck_v2){-1, 0}, 1e-5f));
        CHECK_NEAR(sw.t, 0.4f, 1e-5f);
        CHECK(!ck_sweep_rect(player, (ck_v2){5, 0}, box).hit);
    }

    CTEST("3D overlaps, MTV and raycasts") {
        ck_box a = ck_box_center((ck_v3){0, 0, 0}, (ck_v3){2, 2, 2});
        ck_box b = ck_box_center((ck_v3){1.5f, 0, 0}, (ck_v3){2, 2, 2});
        ck_hit3 hb = ck_col_box_box(a, b);
        CHECK(hb.hit && ck_v3_near(hb.normal, (ck_v3){-1, 0, 0}, 1e-5f));
        CHECK_NEAR(hb.depth, 0.5f, 1e-5f);

        ck_sphere s = {{2.0f, 0, 0}, 1.5f};
        ck_hit3 hsb = ck_col_sphere_box(s, a);
        CHECK(hsb.hit && ck_v3_near(hsb.normal, (ck_v3){1, 0, 0}, 1e-5f));
        CHECK_NEAR(hsb.depth, 0.5f, 1e-5f);

        ck_capsule3 c1 = {{0, 0, 0}, {0, 5, 0}, 1}, c2 = {{1.5f, 2, 0}, {1.5f, 4, 0}, 1};
        CHECK(ck_col_capsule3_capsule3(c1, c2).hit);

        ck_ray_hit3 rb = ck_ray3_box((ck_ray3){{0, 0, 5}, {0, 0, -1}}, a, 100.0f);
        CHECK(rb.hit && ck_v3_near(rb.point, (ck_v3){0, 0, 1}, 1e-5f) && ck_v3_near(rb.normal, (ck_v3){0, 0, 1}, 1e-5f));

        ck_ray_hit3 rs = ck_ray3_sphere((ck_ray3){{0, 0, 5}, {0, 0, -1}}, (ck_sphere){{0, 0, 0}, 2}, 100.0f);
        CHECK(rs.hit && ck_v3_near(rs.point, (ck_v3){0, 0, 2}, 1e-5f));

        ck_plane pl = ck_plane_point_normal((ck_v3){0, 2, 0}, (ck_v3){0, 1, 0});
        ck_ray_hit3 rp = ck_ray3_plane((ck_ray3){{3, 10, -4}, {0, -1, 0}}, pl, 100.0f);
        CHECK(rp.hit && ck_v3_near(rp.point, (ck_v3){3, 2, -4}, 1e-5f));
    }

    CTEST("2D spatial hash matches brute-force on 500 random rects") {
        ck_rand rng = ck_rand_seed(12345);
        enum { N = 500 };
        ck_rect rects[N];
        ck_spatial sp = {0};
        ck_spatial_init(&sp, 32.0f);
        ck_spatial_reserve(&sp, N * 2);

        for (int round = 0; round < 3; round++) {
            ck_spatial_clear(&sp);
            for (int i = 0; i < N; i++) {
                float x = (float)ck_rand_between(&rng, -500.0, 500.0);
                float y = (float)ck_rand_between(&rng, -500.0, 500.0);
                float w = (float)ck_rand_between(&rng, 4.0, 60.0);
                float h = (float)ck_rand_between(&rng, 4.0, 60.0);
                rects[i] = ck_rect_xywh(x, y, w, h);
                ck_spatial_insert(&sp, (uint32_t)i, rects[i]);
            }
            for (int q = 0; q < 20; q++) {
                float x = (float)ck_rand_between(&rng, -400.0, 400.0);
                float y = (float)ck_rand_between(&rng, -400.0, 400.0);
                ck_rect area = ck_rect_xywh(x, y, 80.0f, 80.0f);
                uint32_t got[N];
                size_t n = ck_spatial_query(&sp, area, got, N);
                /* Verify no duplicates and every truly overlapping rect is returned. */
                bool seen[N] = {0};
                for (size_t k = 0; k < n; k++) {
                    CHECK(got[k] < N && !seen[got[k]]);
                    seen[got[k]] = true;
                }
                for (int i = 0; i < N; i++) {
                    if (ck_overlaps_rect_rect(rects[i], area)) CHECK(seen[i]);
                }
            }
        }
        ck_spatial_free(&sp);
    }

    CTEST("2D grid line, DDA raycast and strict LOS (GameDesign & TrashfallC patterns)") {
        /* 1. Bresenham bridge placement (GameDesign mining_world.c pattern) */
        CHECK_EQ_INT(ck_grid_line((ck_iv2){0, 0}, (ck_iv2){0, 0}, NULL, NULL), 1);
        CHECK_EQ_INT(ck_grid_line((ck_iv2){0, 0}, (ck_iv2){5, 2}, NULL, NULL), 6);
        CHECK_EQ_INT(ck_grid_line((ck_iv2){-2, -1}, (ck_iv2){-6, -3}, NULL, NULL), 5);

        test_line_log log = {.stop_at = -1};
        int n = ck_grid_line((ck_iv2){1, 2}, (ck_iv2){6, 4}, test_line_visit, &log);
        CHECK_EQ_INT(n, 6);
        CHECK(ck_iv2_eq(log.cells[0], (ck_iv2){1, 2}));
        CHECK(ck_iv2_eq(log.cells[n - 1], (ck_iv2){6, 4}));
        /* Every consecutive bridge tile is 8-connected */
        for (int i = 1; i < n; i++) CHECK_EQ_INT(ck_iv2_chebyshev(log.cells[i - 1], log.cells[i]), 1);

        /* Early termination when callback returns false */
        test_line_log early = {.stop_at = 3};
        CHECK_EQ_INT(ck_grid_line((ck_iv2){0, 0}, (ck_iv2){10, 0}, test_line_visit, &early), 3);
        CHECK(ck_iv2_eq(early.cells[2], (ck_iv2){2, 0}));

        /* 2. DDA raycast (GameDesign headlamp strict zero-wall-peek light ray) */
        static const char *const cave_rows[6] = {
            "......",
            "..#...",
            "..#...",
            "....#.",
            "...#..",
            "......",
        };
        test_grid cave = {cave_rows, 6, 6};

        /* Cardinal ray hits 1-tile rock wall at (2, 1) with normal (-1, 0) */
        ck_grid_ray_hit h1 = ck_grid_raycast((ck_v2){0.5f, 1.5f}, (ck_v2){1.0f, 0.0f}, 10.0f, test_grid_solid, &cave);
        CHECK(h1.hit && ck_iv2_eq(h1.cell, (ck_iv2){2, 1}) && ck_iv2_eq(h1.normal, (ck_iv2){-1, 0}));
        CHECK_NEAR(h1.t, 1.5f, 1e-4f);

        /* Cutoff before wall returns miss */
        ck_grid_ray_hit h_short = ck_grid_raycast((ck_v2){0.5f, 1.5f}, (ck_v2){1.0f, 0.0f}, 1.0f, test_grid_solid, &cave);
        CHECK(!h_short.hit);

        /* Starting inside solid cell returns immediate hit at t=0 with zero normal */
        ck_grid_ray_hit h_in = ck_grid_raycast((ck_v2){2.3f, 1.7f}, (ck_v2){1.0f, 0.0f}, 5.0f, test_grid_solid, &cave);
        CHECK(h_in.hit && ck_iv2_eq(h_in.cell, (ck_iv2){2, 1}) && ck_iv2_eq(h_in.normal, (ck_iv2){0, 0}));
        CHECK_NEAR(h_in.t, 0.0f, 1e-6f);

        /* Zero direction in open space safely returns miss without hanging */
        CHECK(!ck_grid_raycast((ck_v2){0.5f, 0.5f}, (ck_v2){0.0f, 0.0f}, 5.0f, test_grid_solid, &cave).hit);

        /* Diagonal corner crack at (4, 3) & (3, 4): ray from (3.5, 3.5) along (+1, +1) MUST NOT peek through! */
        ck_grid_ray_hit h_crack = ck_grid_raycast((ck_v2){3.5f, 3.5f}, (ck_v2){1.0f, 1.0f}, 5.0f, test_grid_solid, &cave);
        CHECK(h_crack.hit && h_crack.t <= 0.501f);
        CHECK(ck_iv2_eq(h_crack.cell, (ck_iv2){4, 3}) || ck_iv2_eq(h_crack.cell, (ck_iv2){3, 4}));

        /* 3. Strict no-wall-peek LOS (TrashfallC & GameDesign) */
        CHECK(ck_grid_los((ck_iv2){0, 0}, (ck_iv2){5, 0}, test_grid_solid, &cave));
        CHECK(ck_grid_los((ck_iv2){5, 0}, (ck_iv2){0, 0}, test_grid_solid, &cave));
        CHECK(!ck_grid_los((ck_iv2){0, 1}, (ck_iv2){5, 1}, test_grid_solid, &cave)); /* blocked by (2,1) */
        CHECK(!ck_grid_los((ck_iv2){3, 3}, (ck_iv2){4, 4}, test_grid_solid, &cave)); /* diagonal crack blocked */
        CHECK(!ck_grid_los((ck_iv2){4, 4}, (ck_iv2){3, 3}, test_grid_solid, &cave)); /* symmetric */
        CHECK(ck_grid_los((ck_iv2){0, 0}, (ck_iv2){0, 0}, test_grid_solid, &cave));  /* same open cell */
        CHECK(!ck_grid_los((ck_iv2){2, 1}, (ck_iv2){2, 1}, test_grid_solid, &cave)); /* same solid cell */
    }
}

CTEST_MAIN()
