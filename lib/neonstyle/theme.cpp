#include "neonstyle_priv.h"

#include <QApplication>
#include <QBoxLayout>
#include <QCoreApplication>
#include <QDir>
#include <QEvent>
#include <QFileInfo>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QLabel>
#include <QPalette>
#include <QPixmap>
#include <QProcessEnvironment>
#include <QVBoxLayout>
#include <QWidget>

#include <algorithm>
#include <cstdio>

namespace {

ns_error_sink_fn g_error_sink = nullptr;
void *g_error_sink_ud = nullptr;
bool g_fonts_loaded = false;
QString g_ui_family;
QString g_mono_family;

const char *const kRatingNames[7] = {
    "hate", "dislike", "meh", "none", "like", "love", "adore"
};

const char *const kRatingColours[7] = {
    "#ff4da6", "#ff4da6", "#ff4da6", "#919191", "#61CE3C", "#61CE3C", "#61CE3C"
};

const char kStylesheet[] = R"(
QWidget { background: transparent; color: #dcd6e8; font-family: "Candara", "Segoe UI", "Arial"; font-size: 13px; }
QMainWindow, QDialog, QWidget#neon_window {
  background: #12061c;
  border: 1px solid #b48ce0; }
QWidget#central { background: transparent; }
QToolTip { background: #170824; color: #dcd6e8; border: 1px solid #b48ce0; padding: 4px 7px; }
QLabel { background: transparent; }
QLineEdit, QSpinBox, QComboBox, QDoubleSpinBox {
  background: #07112b; color: #dcd6e8; border-top: 1.5px solid #02050d; border-left: 1.5px solid #02050d;
  border-bottom: 1.5px solid #5e7bc4; border-right: 1.5px solid #5e7bc4; border-radius: 0px;
  padding: 3px 6px; selection-background-color: #1c54d4; selection-color: #ffffff; }
QLineEdit:focus, QSpinBox:focus, QComboBox:focus { border-color: #ff1493; }
QLineEdit#query { background: transparent; border: 0; padding: 0; font-family: "JetBrains Mono", "Cascadia Mono", "Consolas"; }
QComboBox::drop-down { border: 0; width: 18px; }
QComboBox QAbstractItemView { background: #07112b; border: 1px solid #5e7bc4;
  selection-background-color: #1c54d4; selection-color: #ffffff; }
QTableView { background: #07112b; border: 1px solid #5e7bc4; gridline-color: #13214a; outline: 0; }
QHeaderView { background: #170824; }
QHeaderView::section { background: #170824; color: #96CBFE; border: 0; border-bottom: 1px solid #522a78;
  padding: 5px 6px; font-family: "JetBrains Mono", "Cascadia Mono", "Consolas"; font-size: 11px; }
QScrollArea { border: 0; background: transparent; }
QScrollBar:vertical { background: #0b1229; width: 14px; margin: 0; border: 1px solid #5a76ba; }
QScrollBar:horizontal { background: #0b1229; height: 14px; margin: 0; border: 1px solid #5a76ba; }
QScrollBar::handle { background: #254591; border-top: 1px solid #8cb0ff; border-left: 1px solid #8cb0ff;
  border-bottom: 1px solid #071029; border-right: 1px solid #071029; min-height: 24px; min-width: 24px; }
QScrollBar::handle:hover { background: #3057b5; }
QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
QTextBrowser { background: #07112b; border: 1px solid #5e7bc4; }
QSplitter::handle { background: #522a78; }
QSplitter::handle:horizontal { width: 2px; }
QMenu { background: #170824; border-top: 1.5px solid #b48ce0; border-left: 1.5px solid #b48ce0;
  border-bottom: 1.5px solid #05010a; border-right: 1.5px solid #05010a; padding: 4px; }
QMenu::item { padding: 5px 22px 5px 22px; }
QMenu::item:selected { background: #1c54d4; color: #ffffff; }
QMenu::separator { height: 1px; background: #522a78; margin: 4px 6px; }
QMenu::indicator { width: 12px; height: 12px; left: 5px; }
QDockWidget { color: #b3a4c7; }
QDockWidget::title { background: #240d38; padding: 4px 8px; border-top: 1px solid #522a78; }
QProgressBar { background: #09040f; border-top: 1px solid #020105; border-left: 1px solid #020105;
  border-bottom: 1px solid #5a377d; border-right: 1px solid #5a377d; height: 10px; text-align: center; color: transparent; }
QProgressBar::chunk { background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
  stop:0 #ff1493, stop:0.2 #FF6400, stop:0.42 #FBDE2D, stop:0.64 #61CE3C, stop:0.84 #4c83ff, stop:1 #a442ff); }
QSlider::groove:horizontal { background: #09040f; height: 8px; border: 1px solid #5a377d; }
QSlider::sub-page:horizontal { background: qlineargradient(x1:0, y1:0, x2:1, y2:0,
  stop:0 #ff1493, stop:0.5 #FBDE2D, stop:1 #61CE3C); }
QSlider::handle:horizontal { background: #FBDE2D; width: 12px; margin: -5px 0; border: 1px solid #fff7b0; }
QCheckBox, QRadioButton { background: transparent; spacing: 6px; }
QCheckBox::indicator, QRadioButton::indicator { width: 14px; height: 14px; background: #07112b;
  border: 1px solid #5e7bc4; }
QCheckBox::indicator:checked, QRadioButton::indicator:checked { background: #ff1493; border-color: #ff69b4; }
QGroupBox { border: 1px solid #522a78; margin-top: 14px; padding-top: 6px; }
QGroupBox::title { subcontrol-origin: margin; left: 8px; padding: 0 4px; color: #b3a4c7; }
QTabWidget::pane { border: 1px solid #522a78; }
QTabBar::tab { background: #170824; color: #a79ab8; padding: 5px 12px; border: 1px solid #522a78; }
QTabBar::tab:selected { color: #ffffff; background: #5e0838; border-bottom: 2px solid #ff1493; }
QPushButton { background: #5e0838; color: #f8f8f8; border-radius: 4px; padding: 5px 12px;
  border-top: 1.5px solid #ff69b4; border-left: 1.5px solid #ff69b4;
  border-bottom: 1.5px solid #1f0212; border-right: 1.5px solid #1f0212; }
QPushButton:hover { background: #730c46; }
QPushButton:pressed { border-top-color: #1f0212; border-left-color: #1f0212;
  border-bottom-color: #ff69b4; border-right-color: #ff69b4; }
QPushButton:disabled { background: #241633; color: #919191; }
QListWidget { background: #07112b; border: 1px solid #5e7bc4; }
QListWidget::item:selected { background: #1c54d4; color: #ffffff; }
)";

int clampRatingIdx(int value) {
    return std::max(-3, std::min(3, value)) + 3;
}

QString loadFontGroup(const QString &dir, const QStringList &files) {
    QString fam;
    for (const auto &fn : files) {
        const QString full = dir + QLatin1Char('/') + fn;
        if (!QFileInfo::exists(full)) continue;
        const int id = QFontDatabase::addApplicationFont(full);
        if (id >= 0 && fam.isEmpty()) {
            const QStringList fams = QFontDatabase::applicationFontFamilies(id);
            if (!fams.isEmpty()) fam = fams.first();
        }
    }
    return fam;
}

void ensureUserFontsLoaded() {
    if (g_fonts_loaded) return;
    g_fonts_loaded = true;
    const QString winFonts = QStringLiteral("C:/Windows/Fonts");
    g_ui_family = loadFontGroup(winFonts, {
        QStringLiteral("Candara.ttf"),
        QStringLiteral("Candarab.ttf")
    });
    const QString localApp = QProcessEnvironment::systemEnvironment().value(QStringLiteral("LOCALAPPDATA"));
    if (!localApp.isEmpty()) {
        const QString fontDir = QDir(localApp).filePath(QStringLiteral("Microsoft/Windows/Fonts"));
        g_mono_family = loadFontGroup(fontDir, {
            QStringLiteral("JetBrainsMono-Medium.ttf"),
            QStringLiteral("JetBrainsMono-Bold.ttf")
        });
    }
}

}  // namespace

struct ns_app {
    int owned_argc = 1;
    char app_name[16] = "ckit_app";
    char *owned_argv[2] = {app_name, nullptr};
    QApplication *qapp = nullptr;
};

void nsReportError(const char *where, const char *msg) noexcept {
    char buf[512];
    if (where && where[0]) {
        std::snprintf(buf, sizeof(buf), "%s: %s", where, msg ? msg : "");
    } else {
        std::snprintf(buf, sizeof(buf), "%s", msg ? msg : "unknown error");
    }
    std::fprintf(stderr, "UI error: %s\n", buf);
    if (g_error_sink) {
        g_error_sink(buf, g_error_sink_ud);
    }
}

QColor nsColor(const QString &hex, int alpha) {
    QColor c(hex);
    c.setAlpha(alpha);
    return c;
}

QColor nsColor(const char *hex, int alpha) {
    return nsColor(QString::fromUtf8(hex ? hex : NS_TEXT), alpha);
}

QFont nsUiFont(int px, bool bold) {
    QFont f;
    QStringList fams;
    if (!g_ui_family.isEmpty()) fams << g_ui_family;
    fams << QStringLiteral("Candara") << QStringLiteral("Segoe UI") << QStringLiteral("Arial");
    f.setFamilies(fams);
    f.setPixelSize(px);
    if (bold) f.setWeight(QFont::Bold);
    return f;
}

QFont nsMonoFont(int px, bool bold) {
    QFont f;
    QStringList fams;
    if (!g_mono_family.isEmpty()) fams << g_mono_family;
    fams << QStringLiteral("JetBrains Mono") << QStringLiteral("Cascadia Mono") << QStringLiteral("Consolas");
    f.setFamilies(fams);
    f.setPixelSize(px);
    if (bold) f.setWeight(QFont::Bold);
    return f;
}

extern "C" {

const char *ns_rating_name(int value) {
    return kRatingNames[clampRatingIdx(value)];
}

const char *ns_rating_colour(int value) {
    return kRatingColours[clampRatingIdx(value)];
}

void ns_set_error_sink(ns_error_sink_fn fn, void *userdata) {
    g_error_sink = fn;
    g_error_sink_ud = userdata;
}

ns_app *ns_app_create(int *argc, char **argv) {
    NS_SAFE_BEGIN
    auto *app = new ns_app();
    if (argc && argv && *argc > 0) {
        app->qapp = new QApplication(*argc, argv);
    } else {
        app->qapp = new QApplication(app->owned_argc, app->owned_argv);
    }
    return app;
    NS_SAFE_END("ns_app_create")
    return nullptr;
}

void ns_app_destroy(ns_app *app) {
    NS_SAFE_BEGIN
    if (!app) return;
    delete app->qapp;
    delete app;
    NS_SAFE_END("ns_app_destroy")
}

void ns_apply_theme(void) {
    NS_SAFE_BEGIN
    ensureUserFontsLoaded();
    QApplication::setStyle(QStringLiteral("Fusion"));
    QPalette p;
    p.setColor(QPalette::Window, nsColor(NS_PANEL));
    p.setColor(QPalette::WindowText, nsColor(NS_TEXT));
    p.setColor(QPalette::Base, nsColor("#07112b"));
    p.setColor(QPalette::AlternateBase, nsColor(NS_PANEL));
    p.setColor(QPalette::Text, nsColor(NS_TEXT));
    p.setColor(QPalette::Button, nsColor(NS_MAGENTA));
    p.setColor(QPalette::ButtonText, nsColor("#f8f8f8"));
    p.setColor(QPalette::Highlight, nsColor(NS_SELROW));
    p.setColor(QPalette::HighlightedText, nsColor(NS_WHITE));
    p.setColor(QPalette::ToolTipBase, nsColor(NS_PANEL));
    p.setColor(QPalette::ToolTipText, nsColor(NS_TEXT));
    p.setColor(QPalette::PlaceholderText, nsColor(NS_DIM));
    p.setColor(QPalette::Link, nsColor("#ff69b4"));
    p.setColor(QPalette::Mid, nsColor(NS_GREY));
    QApplication::setPalette(p);
    QApplication::setFont(nsUiFont(13));
    if (auto *app = qobject_cast<QApplication *>(QCoreApplication::instance())) {
        app->setStyleSheet(QString::fromUtf8(kStylesheet));
    }
    NS_SAFE_END("ns_apply_theme")
}

void ns_app_process_events(void) {
    NS_SAFE_BEGIN
    QCoreApplication::processEvents();
    NS_SAFE_END("ns_app_process_events")
}

int ns_app_exec(void) {
    NS_SAFE_BEGIN
    return QApplication::exec();
    NS_SAFE_END("ns_app_exec")
    return 1;
}

void ns_post_wakeup(void *qobject_receiver, int event_type) {
    if (!qobject_receiver) return;
    QCoreApplication::postEvent(
        static_cast<QObject *>(qobject_receiver),
        new QEvent(static_cast<QEvent::Type>(event_type)));
}

ns_widget *ns_widget_create(void) {
    NS_SAFE_BEGIN
    auto *w = new QWidget();
    w->setObjectName(QStringLiteral("neon_window"));
    return reinterpret_cast<ns_widget *>(w);
    NS_SAFE_END("ns_widget_create")
    return nullptr;
}

void ns_widget_destroy(ns_widget *w) {
    NS_SAFE_BEGIN
    delete reinterpret_cast<QWidget *>(w);
    NS_SAFE_END("ns_widget_destroy")
}

void ns_widget_set_title(ns_widget *w, const char *utf8_title) {
    NS_SAFE_BEGIN
    if (!w) return;
    reinterpret_cast<QWidget *>(w)->setWindowTitle(QString::fromUtf8(utf8_title ? utf8_title : ""));
    NS_SAFE_END("ns_widget_set_title")
}

void ns_widget_resize(ns_widget *w, int width, int height) {
    NS_SAFE_BEGIN
    if (!w) return;
    reinterpret_cast<QWidget *>(w)->resize(width, height);
    NS_SAFE_END("ns_widget_resize")
}

void ns_widget_show(ns_widget *w) {
    NS_SAFE_BEGIN
    if (!w) return;
    reinterpret_cast<QWidget *>(w)->show();
    NS_SAFE_END("ns_widget_show")
}

bool ns_widget_grab_png(ns_widget *w, const char *utf8_path) {
    NS_SAFE_BEGIN
    if (!w || !utf8_path) return false;
    return reinterpret_cast<QWidget *>(w)->grab().save(QString::fromUtf8(utf8_path));
    NS_SAFE_END("ns_widget_grab_png")
    return false;
}

void *ns_widget_qobject(ns_widget *w) {
    return reinterpret_cast<QWidget *>(w);
}

ns_widget *ns_label_create(const char *utf8_text) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_widget *>(new QLabel(QString::fromUtf8(utf8_text ? utf8_text : "")));
    NS_SAFE_END("ns_label_create")
    return nullptr;
}

ns_layout *ns_vbox_create(ns_widget *parent_or_null) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_layout *>(
        new QVBoxLayout(reinterpret_cast<QWidget *>(parent_or_null)));
    NS_SAFE_END("ns_vbox_create")
    return nullptr;
}

ns_layout *ns_hbox_create(ns_widget *parent_or_null) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_layout *>(
        new QHBoxLayout(reinterpret_cast<QWidget *>(parent_or_null)));
    NS_SAFE_END("ns_hbox_create")
    return nullptr;
}

void ns_box_set_margins(ns_layout *l, int left, int top, int right, int bottom) {
    NS_SAFE_BEGIN
    if (!l) return;
    reinterpret_cast<QBoxLayout *>(l)->setContentsMargins(left, top, right, bottom);
    NS_SAFE_END("ns_box_set_margins")
}

void ns_box_set_spacing(ns_layout *l, int spacing) {
    NS_SAFE_BEGIN
    if (!l) return;
    reinterpret_cast<QBoxLayout *>(l)->setSpacing(spacing);
    NS_SAFE_END("ns_box_set_spacing")
}

void ns_box_add_widget(ns_layout *l, ns_widget *w, int stretch) {
    NS_SAFE_BEGIN
    if (!l || !w) return;
    reinterpret_cast<QBoxLayout *>(l)->addWidget(reinterpret_cast<QWidget *>(w), stretch);
    NS_SAFE_END("ns_box_add_widget")
}

void ns_box_add_layout(ns_layout *l, ns_layout *child, int stretch) {
    NS_SAFE_BEGIN
    if (!l || !child) return;
    reinterpret_cast<QBoxLayout *>(l)->addLayout(reinterpret_cast<QLayout *>(child), stretch);
    NS_SAFE_END("ns_box_add_layout")
}

void ns_box_add_stretch(ns_layout *l, int stretch) {
    NS_SAFE_BEGIN
    if (!l) return;
    reinterpret_cast<QBoxLayout *>(l)->addStretch(stretch);
    NS_SAFE_END("ns_box_add_stretch")
}

}  // extern "C"
