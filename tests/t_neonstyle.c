#include "ctest.h"
#include "neonstyle.h"

#include <stdio.h>
#include <stdlib.h>

#ifndef CKIT_TEST_LOG_DIR
#define CKIT_TEST_LOG_DIR "tests/bin/logs"
#endif

CTEST_SUITE("neonstyle") {
    CTEST("rating names and colours clamp to -3..+3") {
        CHECK_EQ_STR(ns_rating_name(-10), "hate");
        CHECK_EQ_STR(ns_rating_name(-3), "hate");
        CHECK_EQ_STR(ns_rating_name(0), "none");
        CHECK_EQ_STR(ns_rating_name(2), "love");
        CHECK_EQ_STR(ns_rating_name(99), "adore");

        CHECK_EQ_STR(ns_rating_colour(-99), "#ff4da6");
        CHECK_EQ_STR(ns_rating_colour(0), "#919191");
        CHECK_EQ_STR(ns_rating_colour(3), "#61CE3C");
    }

    CTEST("renders offscreen neon widgets to PNG") {
        int argc = 1;
        char prog[] = "t_neonstyle";
        char *argv[] = {prog, NULL};
        ns_app *app = ns_app_create(&argc, argv);
        CHECK(app != NULL);
        ns_apply_theme();

        ns_widget *win = ns_widget_create();
        ns_widget_set_title(win, "Test neon");
        ns_layout *col = ns_vbox_create(win);
        ns_box_set_margins(col, 12, 12, 12, 12);
        ns_box_set_spacing(col, 8);

        ns_titlebar *tb = ns_titlebar_create("CyberMac Platinum");
        ns_box_add_widget(col, ns_titlebar_widget(tb), 0);

        ns_button_opts opts = ns_button_opts_default();
        opts.kind = NS_BK_PINK;
        opts.hint = "O";
        opts.checkable = true;
        ns_button *btn = ns_button_create("Open", &opts);
        CHECK(!ns_button_is_checked(btn));
        ns_button_set_checked(btn, true);
        CHECK(ns_button_is_checked(btn));
        ns_box_add_widget(col, ns_button_widget(btn), 0);

        ns_button *rate = ns_rating_button_create(2);
        ns_button_set_selected(rate, true);
        ns_box_add_widget(col, ns_button_widget(rate), 0);

        ns_facet_list *facets = ns_facet_list_create();
        ns_facet_row rows[] = {
            {"Alpha", "5", 0.5, true, "tip", NULL},
            {"Beta",  "2", 0.2, false, NULL, NS_BLUE},
        };
        ns_facet_list_set_rows(facets, rows, 2);
        ns_box_add_widget(col, ns_facet_list_widget(facets), 0);

        ns_chip_flow *chips = ns_chip_flow_create(false, true);
        ns_chip ch[] = {{"tag:", "demo", NS_TAG, true}};
        ns_chip_flow_set_chips(chips, ch, 1);
        ns_box_add_widget(col, ns_chip_flow_widget(chips), 0);

        ns_seek_track *seek = ns_seek_track_create();
        double marks[] = {3.0, 7.5};
        ns_seek_track_set_state(seek, 10.0, 4.0);
        ns_seek_track_set_marks(seek, marks, 2, 0);
        ns_box_add_widget(col, ns_seek_track_widget(seek), 0);

        ns_hint_line *hints = ns_hint_line_create("[1][2] rate \xc2\xb7 [Space] play", 11);
        ns_box_add_widget(col, ns_hint_line_widget(hints), 0);

        ns_widget_resize(win, 420, 260);
        ns_widget_show(win);
        ns_app_process_events();

        char out_path[512];
        snprintf(out_path, sizeof(out_path), "%s/t_neonstyle_shot.png", CKIT_TEST_LOG_DIR);
        CHECK(ns_widget_grab_png(win, out_path));

        FILE *f = fopen(out_path, "rb");
        CHECK(f != NULL);
        if (f) {
            fseek(f, 0, SEEK_END);
            long sz = ftell(f);
            fclose(f);
            CHECK(sz > 1000);
        }

        ns_widget_destroy(win);
        ns_app_destroy(app);
    }
}

CTEST_MAIN()
