#include "ctest.h"
#include "ckgame.h"

#include <string.h>

typedef struct {
    int id;
    float hp;
} test_ent;

static float grid_cost(int x, int y, void *ctx) {
    const char *const *map = ctx;
    char c = map[y][x];
    if (c == '#') return 0.0f;
    if (c == '~') return 5.0f; /* mud */
    return 1.0f;
}

static bool grid_pass(int x, int y, void *ctx) {
    const char *const *map = ctx;
    return map[y][x] != '#';
}

static bool grid_pipe_pass(int x, int y, void *ctx) {
    const char *const *map = ctx;
    char c = map[y][x];
    return c == 'P' || c == 'S';
}

static bool grid_solid(int x, int y, void *ctx) {
    const char *const *map = ctx;
    return map[y][x] == '#';
}

CTEST_SUITE("ckg_data") {
    CTEST("generational handle pool ABA safety and fuzz") {
        ck_pool p;
        ck_pool_init(&p, sizeof(test_ent));
        ck_pool_reserve(&p, 64);

        test_ent *e = NULL;
        ck_handle h1 = ck_pool_add(&p, (void **)&e);
        e->id = 42, e->hp = 100.0f;
        CHECK(ck_pool_alive(&p, h1) && ck_pool_count(&p) == 1);
        CHECK_EQ_INT(((test_ent *)ck_pool_get(&p, h1))->id, 42);

        CHECK(ck_pool_remove(&p, h1));
        CHECK(!ck_pool_alive(&p, h1) && ck_pool_get(&p, h1) == NULL && !ck_pool_remove(&p, h1));

        /* Reusing the freed slot bumps generation -> old handle stays dead */
        ck_handle h2 = ck_pool_add(&p, (void **)&e);
        CHECK(h2.idx == h1.idx && h2.gen != h1.gen);
        CHECK(!ck_pool_alive(&p, h1) && ck_pool_alive(&p, h2));

        /* Randomized stress against reference table */
        ck_pool_clear(&p);
        CHECK(!ck_pool_alive(&p, h2) && ck_pool_count(&p) == 0);
        enum { MAX_LIVE = 200 };
        ck_handle live[MAX_LIVE];
        int vals[MAX_LIVE];
        size_t live_n = 0;
        ck_rand rng = ck_rand_seed(777);
        int next_val = 1;
        for (int step = 0; step < 5000; step++) {
            if (live_n == 0 || (live_n < MAX_LIVE && (ck_rand_next(&rng) & 1))) {
                test_ent *item = NULL;
                ck_handle h = ck_pool_add(&p, (void **)&item);
                item->id = next_val++;
                live[live_n] = h;
                vals[live_n] = item->id;
                live_n++;
            } else {
                size_t k = (size_t)ck_rand_below(&rng, live_n);
                CHECK(ck_pool_remove(&p, live[k]));
                CHECK(!ck_pool_alive(&p, live[k]));
                live[k] = live[live_n - 1];
                vals[k] = vals[live_n - 1];
                live_n--;
            }
            CHECK_EQ_INT(ck_pool_count(&p), live_n);
        }
        for (size_t i = 0; i < live_n; i++) {
            test_ent *item = ck_pool_get(&p, live[i]);
            CHECK(item && item->id == vals[i]);
        }
        for (size_t i = 0; i < ck_pool_count(&p); i++) {
            ck_handle h = ck_pool_handle_at(&p, i);
            CHECK(ck_pool_get(&p, h) == ck_pool_at(&p, i));
        }
        ck_pool_free(&p);

        /* {0} zero-init + elem_size without calling ck_pool_init must never deref NULL */
        ck_pool z = {0};
        z.elem_size = sizeof(test_ent);
        test_ent *ze = NULL;
        ck_handle zh1 = ck_pool_add(&z, (void **)&ze);
        ze->id = 99;
        CHECK(ck_pool_alive(&z, zh1) && ((test_ent *)ck_pool_get(&z, zh1))->id == 99);
        CHECK(ck_pool_remove(&z, zh1));
        ck_handle zh2 = ck_pool_add(&z, (void **)&ze);
        CHECK(zh2.idx == zh1.idx && zh2.gen != zh1.gen);
        ck_pool_free(&z);
    }

    CTEST("weighted random and shuffle bag") {
        ck_rand rng = ck_rand_seed(42);
        ck_weighted w = {0};
        ck_weighted_add(&w, 1.0f);
        ck_weighted_add(&w, 3.0f);
        ck_weighted_add(&w, 6.0f);
        int counts[3] = {0};
        for (int i = 0; i < 10000; i++) {
            size_t idx = ck_weighted_pick(&w, &rng);
            CHECK(idx < 3);
            counts[idx]++;
        }
        CHECK(counts[0] > 800 && counts[0] < 1200);
        CHECK(counts[1] > 2700 && counts[1] < 3300);
        CHECK(counts[2] > 5700 && counts[2] < 6300);
        ck_weighted_free(&w);

        /* Shuffle bag: every 7 draws must contain 0..6 exactly once */
        ck_bag bag = {0};
        uint32_t drawn = 123;
        CHECK(!ck_bag_try_next(&bag, &rng, &drawn));
        CHECK_EQ_INT(drawn, 123);

        ck_bag_add(&bag, 0, 1);
        CHECK(ck_bag_try_next(&bag, &rng, &drawn) && drawn == 0);

        ck_bag_fill_range(&bag, 7);
        for (int round = 0; round < 20; round++) {
            int seen[7] = {0};
            for (int i = 0; i < 7; i++) {
                uint32_t v = 99;
                CHECK(ck_bag_try_next(&bag, &rng, &v) && v < 7);
                seen[v]++;
            }
            for (int i = 0; i < 7; i++) CHECK_EQ_INT(seen[i], 1);
        }
        ck_bag_free(&bag);
    }

    CTEST("2D grid A* (4-way, 8-way, corner-cut, weighted, unreachable)") {
        static const char *const map[6] = {
            "......",
            ".####.",
            ".#~~#.",
            ".#..#.",
            "....#.",
            "......",
        };
        ck_astar a = {0};
        ck_iv2 path[64];

        /* 4-way around wall */
        size_t len = ck_astar_find(&a, 6, 6, (ck_iv2){0, 0}, (ck_iv2){2, 3}, grid_cost, (void *)map, false, true, path, 64);
        CHECK(len > 0 && ck_iv2_eq(path[0], (ck_iv2){0, 0}) && ck_iv2_eq(path[len - 1], (ck_iv2){2, 3}));
        for (size_t i = 0; i < len; i++) CHECK(map[path[i].y][path[i].x] != '#');
        for (size_t i = 1; i < len; i++) CHECK_EQ_INT(ck_iv2_manhattan(path[i - 1], path[i]), 1);

        /* Truncation returns full path length while writing prefix, distinct from unreachable (0) */
        ck_iv2 short_buf[3];
        size_t full_len = ck_astar_find(&a, 6, 6, (ck_iv2){0, 0}, (ck_iv2){2, 3}, grid_cost, (void *)map, false, true, short_buf, 3);
        CHECK_EQ_INT(full_len, len);
        CHECK(ck_iv2_eq(short_buf[0], path[0]) && ck_iv2_eq(short_buf[1], path[1]) && ck_iv2_eq(short_buf[2], path[2]));
        CHECK_EQ_INT(ck_astar_find(&a, 6, 6, (ck_iv2){0, 0}, (ck_iv2){2, 3}, grid_cost, (void *)map, false, true, NULL, 0), len);

        /* 8-way with no_corner_cut vs corner cut */
        static const char *const diag_map[3] = {
            ".#.",
            "#..",
            "...",
        };
        size_t blocked = ck_astar_find(&a, 3, 3, (ck_iv2){0, 0}, (ck_iv2){1, 1}, grid_cost, (void *)diag_map, true, true, path, 64);
        CHECK_EQ_INT(blocked, 0);
        size_t cut = ck_astar_find(&a, 3, 3, (ck_iv2){0, 0}, (ck_iv2){1, 1}, grid_cost, (void *)diag_map, true, false, path, 64);
        CHECK_EQ_INT(cut, 2);

        /* Unreachable walled-off tile */
        static const char *const sealed[3] = {
            ".#.",
            "###",
            "...",
        };
        CHECK_EQ_INT(ck_astar_find(&a, 3, 3, (ck_iv2){0, 0}, (ck_iv2){2, 2}, grid_cost, (void *)sealed, true, true, path, 64), 0);
        ck_astar_free(&a);
    }

    CTEST("2D grid multi-source BFS / flow field (TrashfallC & GameDesign patterns)") {
        ck_grid_bfs bfs = {0};
        /* {0}-init queries before run are safe */
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 0, 0), -1);
        CHECK(ck_iv2_eq(ck_grid_bfs_next(&bfs, 2, 3), (ck_iv2){2, 3}));

        /* 1. TrashfallC crowd flow field: 8-way no-corner-cut + LOS integration */
        static const char *const arena[6] = {
            "......",
            ".####.",
            "....#.",
            ".##.#.",
            ".#....",
            "......",
        };
        ck_iv2 target = {5, 0};
        size_t reached = ck_grid_bfs_run(&bfs, 6, 6, &target, 1, grid_pass, (void *)arena, true, true, 0);
        CHECK(reached > 20);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 5, 0), 0);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 1, 1), -1); /* wall */

        /* Follow flow-field parent pointers from unit at (0, 5) all the way to target (5, 0) */
        ck_iv2 cur = {0, 5};
        int steps = 0;
        while (!ck_iv2_eq(cur, target) && steps < 64) {
            ck_iv2 nxt = ck_grid_bfs_next(&bfs, cur.x, cur.y);
            CHECK(!ck_iv2_eq(nxt, cur));
            CHECK(arena[nxt.y][nxt.x] != '#');
            CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, nxt.x, nxt.y), ck_grid_bfs_dist(&bfs, cur.x, cur.y) - 1);
            /* Verify no corner cutting on diagonal steps */
            if (nxt.x != cur.x && nxt.y != cur.y) {
                CHECK(arena[cur.y][nxt.x] != '#' && arena[nxt.y][cur.x] != '#');
            }
            cur = nxt;
            steps++;
        }
        CHECK(ck_iv2_eq(cur, target));
        /* LOS check from (0, 0) to (5, 0) is clear, while (0, 2) to (5, 0) is blocked by wall */
        CHECK(ck_grid_los((ck_iv2){0, 0}, target, grid_solid, (void *)arena));
        CHECK(!ck_grid_los((ck_iv2){0, 2}, target, grid_solid, (void *)arena));

        /* 2. GameDesign multi-source pipe/power network BFS (sim.c pattern) */
        static const char *const pipes[5] = {
            "SPP..",
            "..P..",
            "#.P.S",
            "PPP.P",
            ".....",
        };
        ck_iv2 sources[2] = {{0, 0}, {4, 2}};
        size_t powered = ck_grid_bfs_run(&bfs, 5, 5, sources, 2, grid_pipe_pass, (void *)pipes, false, true, 0);
        CHECK_EQ_INT(powered, 10);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 0, 0), 0);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 4, 2), 0);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 4, 3), 1);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 0, 3), 7);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 3, 3), -1); /* disconnected gap */

        /* max_dist limit */
        size_t limited = ck_grid_bfs_run(&bfs, 5, 5, sources, 2, grid_pipe_pass, (void *)pipes, false, true, 2);
        CHECK_EQ_INT(limited, 5);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 2, 0), 2);
        CHECK_EQ_INT(ck_grid_bfs_dist(&bfs, 2, 1), -1);

        ck_grid_bfs_free(&bfs);
    }

    CTEST("stateless deterministic coordinate hash (GameDesign tile variation pattern)") {
        CHECK(ck_hash2i(10, -5, 42u) == ck_hash2i(10, -5, 42u));
        CHECK(ck_hash2i(10, -5, 42u) != ck_hash2i(10, -5, 43u));
        CHECK(ck_hash2i(10, -5, 42u) != ck_hash2i(-5, 10, 42u));
        CHECK(ck_hash3i(1, 2, 3, 7u) == ck_hash3i(1, 2, 3, 7u));
        CHECK(ck_hash3i(1, 2, 3, 7u) != ck_hash3i(1, 2, 4, 7u));

        /* Range [0, 1) and rough uniformity across a 32x32 tilemap */
        double sum2 = 0.0, sum3 = 0.0;
        for (int y = -16; y < 16; y++) {
            for (int x = -16; x < 16; x++) {
                float h2 = ck_hash2f(x, y, 1337u);
                float h3 = ck_hash3f(x, y, x + y, 1337u);
                CHECK(h2 >= 0.0f && h2 < 1.0f);
                CHECK(h3 >= 0.0f && h3 < 1.0f);
                sum2 += h2;
                sum3 += h3;
            }
        }
        double mean2 = sum2 / 1024.0;
        double mean3 = sum3 / 1024.0;
        CHECK(mean2 > 0.42 && mean2 < 0.58);
        CHECK(mean3 > 0.42 && mean3 < 0.58);
    }

    CTEST("deterministic 2D/3D noise, tiling and fBm") {
        float a = ck_noise2(1.37f, -4.25f, 99u);
        float b = ck_noise2(1.37f, -4.25f, 99u);
        CHECK(a == b && a >= -1.0f && a <= 1.0f);
        CHECK(ck_noise2(1.37f, -4.25f, 100u) != a);

        float n3 = ck_noise3(0.4f, 1.7f, -2.3f, 7u);
        CHECK(n3 >= -1.0f && n3 <= 1.0f);

        /* Tiling periodicity */
        CHECK_NEAR(ck_noise2_tile(1.25f, 2.75f, 8, 4, 55u), ck_noise2_tile(9.25f, 6.75f, 8, 4, 55u), 1e-6f);

        float f2 = ck_fbm2(2.1f, 3.4f, 4, 2.0f, 0.5f, 12u);
        float f3 = ck_fbm3(2.1f, 3.4f, 0.5f, 4, 2.0f, 0.5f, 12u);
        float r2 = ck_ridged2(2.1f, 3.4f, 4, 2.0f, 0.5f, 12u);
        CHECK(f2 >= -1.0f && f2 <= 1.0f);
        CHECK(f3 >= -1.0f && f3 <= 1.0f);
        CHECK(r2 >= 0.0f && r2 <= 1.0f);
    }
}

CTEST_MAIN()
