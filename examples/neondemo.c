/*
 * neondemo.c - A window showing the 1991 CyberMac Platinum look: pinstripe
 * titlebar, Platinum buttons with default ring and sculpted keycaps, rating
 * tiles, sunken cobalt facet list with striped scrollbar, green+yellow chips,
 * segmented rainbow seek track and key hints, written in pure C17.
 *
 * Run with NEON_DEMO_SHOT=out.png (and QT_QPA_PLATFORM=offscreen
 * QT_QPA_FONTDIR=C:/Windows/Fonts) to save a screenshot instead of opening
 * the event loop.
 */
#include "neonstyle.h"

#include <stdio.h>
#include <stdlib.h>

static void on_demo_click(void *userdata) {
    const char *label = (const char *)userdata;
    printf("clicked %s\n", label);
    fflush(stdout);
}

int main(int argc, char **argv) {
    ns_app *app = ns_app_create(&argc, argv);
    if (!app) return 1;
    ns_apply_theme();

    ns_widget *win = ns_widget_create();
    ns_widget_set_title(win, "CyberMac Platinum '91");
    ns_layout *col = ns_vbox_create(win);
    ns_box_set_margins(col, 14, 10, 14, 14);
    ns_box_set_spacing(col, 12);

    ns_titlebar *tb = ns_titlebar_create("CyberMac Platinum '91");
    ns_box_add_widget(col, ns_titlebar_widget(tb), 0);

    ns_layout *row = ns_hbox_create(NULL);
    ns_box_set_spacing(row, 8);

    struct {
        const char *text;
        ns_button_kind kind;
        const char *hint;
    } buttons[] = {
        {"Search", NS_BK_PINK, "\xe2\x86\xb5"},
        {"Open",   NS_BK_MAGENTA, "O"},
        {"\xe2\x98\x85 Fav", NS_BK_GOLD, "S"},
        {"Reveal", NS_BK_MAGENTA, ""},
        {"Map",    NS_BK_GREY, "M"},
    };
    for (size_t i = 0; i < sizeof(buttons) / sizeof(buttons[0]); i++) {
        ns_button_opts opts = ns_button_opts_default();
        opts.kind = buttons[i].kind;
        opts.hint = buttons[i].hint;
        ns_button *b = ns_button_create(buttons[i].text, &opts);
        ns_button_on_click(b, on_demo_click, (void *)buttons[i].text);
        ns_box_add_widget(row, ns_button_widget(b), 0);
    }
    ns_box_add_stretch(row, 1);
    ns_box_add_layout(col, row, 0);

    ns_layout *rates = ns_hbox_create(NULL);
    ns_box_set_spacing(rates, 6);
    for (int v = -3; v <= 3; v++) {
        ns_button *b = ns_rating_button_create(v);
        ns_button_set_selected(b, v == 2);
        ns_box_add_widget(rates, ns_button_widget(b), 1);
    }
    ns_box_add_layout(col, rates, 0);

    ns_facet_list *facets = ns_facet_list_create();
    ns_facet_row frows[] = {
        {"Selected row", "12", 0.0,  true,  NULL, NULL},
        {"Another row",  "7",  0.6,  false, NULL, NULL},
        {"Third row",    "3",  0.25, false, NULL, NULL},
    };
    ns_facet_list_set_rows(facets, frows, sizeof(frows) / sizeof(frows[0]));
    ns_box_add_widget(col, ns_facet_list_widget(facets), 0);

    ns_chip_flow *chips = ns_chip_flow_create(false, true);
    ns_chip ch[] = {
        {"tag:", "example",    NS_TAG, false},
        {"len:", "5\xe2\x80\x93" "20m", NS_TAG, false},
        {NULL,   "plain chip", NS_TAG, false},
    };
    ns_chip_flow_set_chips(chips, ch, sizeof(ch) / sizeof(ch[0]));
    ns_box_add_widget(col, ns_chip_flow_widget(chips), 0);

    ns_seek_track *seek = ns_seek_track_create();
    double marks[] = {22.0, 72.0};
    ns_seek_track_set_state(seek, 100.0, 62.0);
    ns_seek_track_set_marks(seek, marks, 2, 0);
    ns_box_add_widget(col, ns_seek_track_widget(seek), 0);

    ns_hint_line *hints = ns_hint_line_create("[Enter] search   [O] open   [S] fav   [M] map", 12);
    ns_box_add_widget(col, ns_hint_line_widget(hints), 0);
    ns_box_add_stretch(col, 1);

    ns_widget_resize(win, 640, 445);
    ns_widget_show(win);

    int exit_code = 0;
    const char *shot = getenv("NEON_DEMO_SHOT");
    if (shot && shot[0] != '\0') {
        ns_app_process_events();
        bool ok = ns_widget_grab_png(win, shot);
        printf("%s\n", ok ? "true" : "false");
        exit_code = ok ? 0 : 1;
    } else {
        exit_code = ns_app_exec();
    }

    ns_widget_destroy(win);
    ns_app_destroy(app);
    return exit_code;
}
