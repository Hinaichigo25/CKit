/*
 * neonstyle.h - Pure C17 API for the 1991 CyberMac Platinum Qt 6.8.3 look and painted widgets.
 *
 * Implemented in C++17 (lib/neonstyle/) on top of Qt6::Widgets. C applications
 * include only this header and never need a C++ compiler for their own sources.
 *
 * Use:
 *   ns_app *app = ns_app_create(&argc, argv);
 *   ns_apply_theme();
 *   ...
 *   ns_app_exec();
 *   ns_app_destroy(app);
 */
#ifndef CKIT_NEONSTYLE_H
#define CKIT_NEONSTYLE_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Theme colours (1991 CyberMac Platinum palette). */
#define NS_BG       "#07020d"
#define NS_PANEL    "#12061c"
#define NS_BORDER   "#522a78"
#define NS_ROWLINE  "#13214a"
#define NS_TEXT     "#dcd6e8"
#define NS_DIM      "#919191"
#define NS_MID      "#a79ab8"
#define NS_SNIP     "#b3a4c7"
#define NS_PINK     "#ff1493"
#define NS_MAGENTA  "#5e0838"
#define NS_GREY     "#241633"
#define NS_GOLD     "#FBDE2D"
#define NS_BLUE     "#4c83ff"
#define NS_SOFTBLUE "#96CBFE"
#define NS_TAG      "#afd8af"
#define NS_STAMP    "#9fc59f"
#define NS_STR      "#61CE3C"
#define NS_SELROW   "#1c54d4"
#define NS_WHITE    "#ffffff"

#define NS_FACET_ROW_H 28

typedef struct ns_app ns_app;
typedef struct ns_widget ns_widget;
typedef struct ns_layout ns_layout;
typedef struct ns_titlebar ns_titlebar;
typedef struct ns_button ns_button;
typedef struct ns_facet_list ns_facet_list;
typedef struct ns_chip_flow ns_chip_flow;
typedef struct ns_seek_track ns_seek_track;
typedef struct ns_hint_line ns_hint_line;

typedef void (*ns_error_sink_fn)(const char *msg, void *userdata);
typedef void (*ns_void_cb)(void *userdata);
typedef void (*ns_index_cb)(int index, void *userdata);
typedef void (*ns_menu_cb)(int index, int global_x, int global_y, void *userdata);
typedef void (*ns_seek_cb)(double seconds, void *userdata);

/* Rating helpers (-3..+3, clamped). */
const char *ns_rating_name(int value);
const char *ns_rating_colour(int value);

/* Application & Qt helpers. */
ns_app *ns_app_create(int *argc, char **argv);
void ns_app_destroy(ns_app *app);
void ns_apply_theme(void);
void ns_app_process_events(void);
int ns_app_exec(void);
void ns_post_wakeup(void *qobject_receiver, int event_type);
void ns_set_error_sink(ns_error_sink_fn fn, void *userdata);

/* Generic widgets and box layouts for pure-C windows. */
ns_widget *ns_widget_create(void);
void ns_widget_destroy(ns_widget *w);
void ns_widget_set_title(ns_widget *w, const char *utf8_title);
void ns_widget_resize(ns_widget *w, int width, int height);
void ns_widget_show(ns_widget *w);
bool ns_widget_grab_png(ns_widget *w, const char *utf8_path);
void *ns_widget_qobject(ns_widget *w);

ns_widget *ns_label_create(const char *utf8_text);

ns_layout *ns_vbox_create(ns_widget *parent_or_null);
ns_layout *ns_hbox_create(ns_widget *parent_or_null);
void ns_box_set_margins(ns_layout *l, int left, int top, int right, int bottom);
void ns_box_set_spacing(ns_layout *l, int spacing);
void ns_box_add_widget(ns_layout *l, ns_widget *w, int stretch);
void ns_box_add_layout(ns_layout *l, ns_layout *child, int stretch);
void ns_box_add_stretch(ns_layout *l, int stretch);

/* Platinum pinstripe titlebar */
ns_titlebar *ns_titlebar_create(const char *utf8_title);
void ns_titlebar_set_title(ns_titlebar *tb, const char *utf8_title);
ns_widget *ns_titlebar_widget(ns_titlebar *tb);

/* NeonButton */
typedef enum ns_button_kind {
    NS_BK_PINK = 0,
    NS_BK_MAGENTA,
    NS_BK_GREY,
    NS_BK_GOLD,
    NS_BK_WHITE,
    NS_BK_RATING
} ns_button_kind;

typedef struct ns_button_opts {
    ns_button_kind kind;
    ns_button_kind checked_kind;
    const char *hint;       /* key-cap text, NULL or "" for none */
    bool checkable;
    bool align_left;
    bool bold;
    bool mono;
    int text_px;            /* default 14 */
    int pad_x;              /* default 13 */
} ns_button_opts;

ns_button_opts ns_button_opts_default(void);
ns_button *ns_button_create(const char *utf8_text, const ns_button_opts *opts);
ns_button *ns_rating_button_create(int value);
void ns_button_set_selected(ns_button *b, bool selected);
void ns_button_set_checked(ns_button *b, bool checked);
bool ns_button_is_checked(const ns_button *b);
void ns_button_set_text(ns_button *b, const char *utf8_text);
void ns_button_on_click(ns_button *b, ns_void_cb cb, void *userdata);
ns_widget *ns_button_widget(ns_button *b);

/* FacetList */
typedef struct ns_facet_row {
    const char *label;
    const char *count;
    double fraction;        /* 0 for none */
    bool selected;
    const char *tip;        /* NULL or "" for none */
    const char *ink;        /* label hex colour; NULL or "" = NS_TEXT */
} ns_facet_row;

ns_facet_list *ns_facet_list_create(void);
void ns_facet_list_set_rows(ns_facet_list *f, const ns_facet_row *rows, size_t count);
void ns_facet_list_on_click(ns_facet_list *f, ns_index_cb cb, void *userdata);
void ns_facet_list_on_menu(ns_facet_list *f, ns_menu_cb cb, void *userdata);
ns_widget *ns_facet_list_widget(ns_facet_list *f);

/* ChipFlow */
typedef struct ns_chip {
    const char *key;        /* drawn yellow before value; NULL or "" for none */
    const char *value;
    const char *ink;        /* value hex colour; NULL or "" = NS_TAG */
    bool closable;
} ns_chip;

ns_chip_flow *ns_chip_flow_create(bool mono, bool wrap);
void ns_chip_flow_set_chips(ns_chip_flow *c, const ns_chip *chips, size_t count);
void ns_chip_flow_on_click(ns_chip_flow *c, ns_index_cb cb, void *userdata);
void ns_chip_flow_on_close(ns_chip_flow *c, ns_index_cb cb, void *userdata);
void ns_chip_flow_on_menu(ns_chip_flow *c, ns_menu_cb cb, void *userdata);
ns_widget *ns_chip_flow_widget(ns_chip_flow *c);

/* SeekTrack */
ns_seek_track *ns_seek_track_create(void);
void ns_seek_track_set_state(ns_seek_track *t, double duration, double position);
void ns_seek_track_set_marks(ns_seek_track *t, const double *marks, size_t count, int current);
void ns_seek_track_on_seek(ns_seek_track *t, ns_seek_cb cb, void *userdata);
ns_widget *ns_seek_track_widget(ns_seek_track *t);

/* HintLine */
ns_hint_line *ns_hint_line_create(const char *utf8_spec, int px);
ns_widget *ns_hint_line_widget(ns_hint_line *h);

#ifdef __cplusplus
}
#endif

#endif /* CKIT_NEONSTYLE_H */
