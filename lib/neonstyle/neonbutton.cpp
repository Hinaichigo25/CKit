#include "neonstyle_priv.h"

#include <QBrush>
#include <QCursor>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>
#include <QPushButton>

#include <algorithm>

double nsHintWidth(const QString &hint) {
    if (hint.isEmpty()) return 0.0;
    return static_cast<double>(QFontMetrics(nsMonoFont(10, true)).horizontalAdvance(hint)) + 12.0;
}

void nsDrawBevel(QPainter &p, const QRectF &r, const QColor &fill, const QColor &hi,
                 const QColor &lo, bool sunken, double hiW, double loW) {
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawRect(r);
    const QColor &tl = sunken ? lo : hi;
    const QColor &br = sunken ? hi : lo;
    p.setPen(QPen(tl, hiW));
    p.drawLine(r.bottomLeft(), r.topLeft());
    p.drawLine(r.topLeft(), r.topRight());
    p.setPen(QPen(br, loW));
    p.drawLine(r.topRight(), r.bottomRight());
    p.drawLine(r.bottomRight(), r.bottomLeft());
    p.restore();
}

void nsDrawSparkle(QPainter &p, double cx, double cy, double r, const QColor &c) {
    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    QPainterPath path;
    const double in = r * 0.22;
    path.moveTo(cx, cy - r);
    path.quadTo(cx + in, cy - in, cx + r, cy);
    path.quadTo(cx + in, cy + in, cx, cy + r);
    path.quadTo(cx - in, cy + in, cx - r, cy);
    path.quadTo(cx - in, cy - in, cx, cy - r);
    path.closeSubpath();
    p.drawPath(path);
    p.restore();
}

void nsDrawHeart(QPainter &p, double cx, double cy, double r, const QColor &c, bool filled) {
    p.save();
    QPainterPath path;
    path.moveTo(cx, cy + r * 0.85);
    path.cubicTo(cx - r * 1.35, cy + r * 0.05, cx - r * 0.95, cy - r * 0.95, cx, cy - r * 0.30);
    path.cubicTo(cx + r * 0.95, cy - r * 0.95, cx + r * 1.35, cy + r * 0.05, cx, cy + r * 0.85);
    path.closeSubpath();
    if (filled) {
        p.setPen(Qt::NoPen);
        p.setBrush(c);
    } else {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(c, 1.2));
    }
    p.drawPath(path);
    p.restore();
}

void nsDrawKeyCap(QPainter &p, double x, double cy, const QString &hint,
                  const QColor &faceCol, const QColor &inkCol) {
    const double w = nsHintWidth(hint);
    const double h = 18.0;
    const QRectF outer(x, cy - h / 2.0, w, h);

    p.save();
    p.setPen(Qt::NoPen);
    p.setBrush(nsColor("#07020c"));
    p.drawRoundedRect(outer, 2.5, 2.5);

    p.setBrush(faceCol.darker(165));
    p.drawRoundedRect(outer.adjusted(0.0, 0.0, -0.8, -0.8), 2.5, 2.5);

    const QRectF face = outer.adjusted(1.5, 1.0, -2.0, -3.5);
    p.setBrush(faceCol);
    p.setPen(QPen(QColor(255, 255, 255, 165), 0.8));
    p.drawRoundedRect(face, 1.5, 1.5);

    p.setFont(nsMonoFont(10, true));
    p.setPen(inkCol);
    p.drawText(face, Qt::AlignCenter, hint);
    p.restore();
}

namespace {

class NeonButtonWidget final : public QPushButton {
public:
    ns_button_kind kind = NS_BK_MAGENTA;
    ns_button_kind checkedKind = NS_BK_PINK;
    QString hint;
    QString sub;
    int rating = 0;
    bool selected = false;
    bool alignLeft = false;
    int textPx = 14;
    bool bold = true;
    int padX = 13;
    bool mono = false;
    ns_void_cb onClick = nullptr;
    void *onClickUd = nullptr;

    explicit NeonButtonWidget(const QString &text) : QPushButton(text) {
        setAttribute(Qt::WA_Hover, true);
        setCursor(QCursor(Qt::PointingHandCursor));
        setFocusPolicy(Qt::NoFocus);
        QObject::connect(this, &QPushButton::clicked, this, [this]() {
            NS_SAFE_BEGIN
            if (onClick) onClick(onClickUd);
            NS_SAFE_END("NeonButton::clicked")
        });
    }

    ns_button_kind currentKind() const {
        return (isCheckable() && isChecked()) ? checkedKind : kind;
    }

    QFont textFont() const {
        if (kind == NS_BK_RATING) return nsMonoFont(12, true);
        if (mono) return nsMonoFont(textPx, bold);
        return nsUiFont(textPx, bold);
    }

    double contentWidth() const {
        QFontMetrics fm(textFont());
        double w = static_cast<double>(fm.horizontalAdvance(text()));
        if (!hint.isEmpty()) w += 7.0 + nsHintWidth(hint);
        return w;
    }

    QSize preferredSize() const {
        if (kind == NS_BK_RATING) return QSize(64, 48);
        const int h = std::max(38, textPx + 24);
        const int extra = (currentKind() == NS_BK_PINK) ? 10 : 4;
        return QSize(static_cast<int>(contentWidth() + 2.0 * padX + extra), h);
    }

    QSize sizeHint() const override { return preferredSize(); }
    QSize minimumSizeHint() const override { return preferredSize(); }

protected:
    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const ns_button_kind k = currentKind();
        const bool down = isDown();
        const bool hover = underMouse() && isEnabled();
        p.setOpacity(isEnabled() ? 1.0 : 0.45);

        if (k == NS_BK_RATING) {
            const QRectF cell(0.5, 0.5, width() - 1.0, height() - 1.0);
            const bool sunken = selected || down;
            QColor fill = selected ? nsColor("#133610") : nsColor(hover ? "#2b1545" : "#221036");
            QColor hi = selected ? nsColor(NS_STR) : nsColor("#7b52a8");
            QColor lo = nsColor("#05010a");
            nsDrawBevel(p, cell, fill, hi, lo, sunken, 1.4, 1.7);

            if (selected) {
                nsDrawSparkle(p, cell.right() - 8.0, cell.y() + 7.5, 3.6, nsColor(NS_GOLD));
            } else if (rating > 0) {
                nsDrawHeart(p, cell.right() - 8.0, cell.y() + 8.0, 2.6, nsColor(NS_STR, 175), rating >= 2);
            }

            const QColor numInk = selected ? nsColor(NS_WHITE)
                                           : (rating < 0 ? nsColor("#ff4da6") : (rating > 0 ? nsColor(NS_STR) : nsColor(NS_DIM)));
            const QColor subInk = selected ? nsColor("#d5f7cc") : nsColor("#9b8eb0");
            const double shift = down ? 1.0 : 0.0;

            p.setFont(nsMonoFont(12, true));
            p.setPen(numInk);
            p.drawText(QRectF(cell.x(), cell.y() + 3.0 + shift, cell.width(), 20.0),
                       Qt::AlignHCenter | Qt::AlignBottom, text());
            p.setFont(nsUiFont(11, selected));
            p.setPen(subInk);
            p.drawText(QRectF(cell.x(), cell.y() + 21.0 + shift, cell.width(), 19.0),
                       Qt::AlignHCenter | Qt::AlignTop, sub);
            return;
        }

        // Classic Mac Platinum button (4px rounded-square; NS_BK_PINK gets bold outer default ring)
        const bool isDefault = (k == NS_BK_PINK);
        const QRectF r = isDefault
            ? QRectF(4.0, 4.0, width() - 8.0, height() - 8.0)
            : QRectF(1.0, 3.0, width() - 2.0, height() - 6.0);

        QColor fill, hi, lo, ink, capFace, capInk;
        if (k == NS_BK_PINK) {
            fill = nsColor(hover ? "#ff2ea0" : NS_PINK);
            hi = nsColor("#ffb3dc");
            lo = nsColor("#590331");
            ink = nsColor(NS_WHITE);
            capFace = nsColor("#ffd4ec");
            capInk = nsColor("#2b0218");
        } else if (k == NS_BK_MAGENTA) {
            fill = nsColor(hover ? "#750c48" : NS_MAGENTA);
            hi = nsColor("#ff69b4");
            lo = nsColor("#1f0212");
            ink = nsColor("#f8f8f8");
            capFace = nsColor("#eadcf5");
            capInk = nsColor("#1c0626");
        } else if (k == NS_BK_GOLD) {
            fill = nsColor(hover ? "#4a3d00" : "#382e00");
            hi = nsColor("#fff08a");
            lo = nsColor("#141000");
            ink = nsColor(NS_GOLD);
            capFace = nsColor("#fff1a8");
            capInk = nsColor("#241b00");
        } else if (k == NS_BK_WHITE) {
            fill = nsColor(hover ? "#ffffff" : "#f4e8ff");
            hi = nsColor(NS_WHITE);
            lo = nsColor(NS_BORDER);
            ink = nsColor(NS_PANEL);
            capFace = nsColor("#dfd4eb");
            capInk = nsColor("#170a24");
        } else {
            fill = nsColor(hover ? "#321f47" : NS_GREY);
            hi = nsColor("#9b79c2");
            lo = nsColor("#0a0512");
            ink = nsColor(NS_TEXT);
            capFace = nsColor("#dfd4eb");
            capInk = nsColor("#170a24");
        }

        if (isDefault) {
            p.setPen(QPen(nsColor("#ff69b4"), 2.2));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r.adjusted(-2.5, -2.5, 2.5, 2.5), 6.0, 6.0);
        }

        p.setBrush(fill);
        p.setPen(QPen(nsColor("#000000"), 1.2));
        p.drawRoundedRect(r, 4.0, 4.0);

        const QColor &tl = down ? lo : hi;
        const QColor &br = down ? hi : lo;
        p.setPen(QPen(tl, 1.1));
        p.drawLine(QPointF(r.x() + 3.0, r.y() + 1.5), QPointF(r.right() - 3.0, r.y() + 1.5));
        p.drawLine(QPointF(r.x() + 1.5, r.y() + 3.0), QPointF(r.x() + 1.5, r.bottom() - 3.0));
        p.setPen(QPen(br, 1.2));
        p.drawLine(QPointF(r.x() + 3.0, r.bottom() - 1.5), QPointF(r.right() - 3.0, r.bottom() - 1.5));
        p.drawLine(QPointF(r.right() - 1.5, r.y() + 3.0), QPointF(r.right() - 1.5, r.bottom() - 3.0));

        const double shift = down ? 1.0 : 0.0;
        const QFont font = textFont();
        p.setFont(font);
        const QFontMetrics fm(font);
        const double tw = static_cast<double>(fm.horizontalAdvance(text()));
        const double cw = contentWidth();
        const double x0 = (alignLeft ? (r.x() + padX) : (r.x() + (r.width() - cw) / 2.0)) + shift;
        const double cy = r.y() + r.height() / 2.0 + shift;

        p.setPen(ink);
        p.drawText(QRectF(x0, r.y() + shift, tw + 2.0, r.height()),
                   Qt::AlignLeft | Qt::AlignVCenter, text());
        if (!hint.isEmpty()) {
            nsDrawKeyCap(p, x0 + tw + 7.0, cy, hint, capFace, capInk);
        }
        NS_SAFE_END("NeonButton::paintEvent")
    }
};

}  // namespace

extern "C" {

ns_button_opts ns_button_opts_default(void) {
    ns_button_opts o{};
    o.kind = NS_BK_MAGENTA;
    o.checked_kind = NS_BK_PINK;
    o.hint = nullptr;
    o.checkable = false;
    o.align_left = false;
    o.bold = true;
    o.mono = false;
    o.text_px = 14;
    o.pad_x = 13;
    return o;
}

ns_button *ns_button_create(const char *utf8_text, const ns_button_opts *opts) {
    NS_SAFE_BEGIN
    ns_button_opts def = ns_button_opts_default();
    const ns_button_opts &o = opts ? *opts : def;
    auto *b = new NeonButtonWidget(QString::fromUtf8(utf8_text ? utf8_text : ""));
    b->kind = o.kind;
    b->checkedKind = o.checked_kind;
    b->hint = QString::fromUtf8(o.hint ? o.hint : "");
    b->alignLeft = o.align_left;
    b->bold = o.bold;
    b->mono = o.mono;
    b->textPx = o.text_px > 0 ? o.text_px : 14;
    b->padX = o.pad_x > 0 ? o.pad_x : 13;
    b->setCheckable(o.checkable);
    return reinterpret_cast<ns_button *>(b);
    NS_SAFE_END("ns_button_create")
    return nullptr;
}

ns_button *ns_rating_button_create(int value) {
    NS_SAFE_BEGIN
    QString lbl = value > 0 ? QStringLiteral("+%1").arg(value) : QString::number(value);
    auto *b = new NeonButtonWidget(lbl);
    b->kind = NS_BK_RATING;
    b->checkedKind = NS_BK_PINK;
    b->textPx = 12;
    b->rating = value;
    b->sub = QString::fromUtf8(ns_rating_name(value));
    b->setMinimumHeight(48);
    return reinterpret_cast<ns_button *>(b);
    NS_SAFE_END("ns_rating_button_create")
    return nullptr;
}

void ns_button_set_selected(ns_button *b, bool selected) {
    NS_SAFE_BEGIN
    if (!b) return;
    auto *w = reinterpret_cast<NeonButtonWidget *>(b);
    w->selected = selected;
    w->update();
    NS_SAFE_END("ns_button_set_selected")
}

void ns_button_set_checked(ns_button *b, bool checked) {
    NS_SAFE_BEGIN
    if (!b) return;
    reinterpret_cast<NeonButtonWidget *>(b)->setChecked(checked);
    NS_SAFE_END("ns_button_set_checked")
}

bool ns_button_is_checked(const ns_button *b) {
    NS_SAFE_BEGIN
    if (!b) return false;
    return reinterpret_cast<const NeonButtonWidget *>(b)->isChecked();
    NS_SAFE_END("ns_button_is_checked")
    return false;
}

void ns_button_set_text(ns_button *b, const char *utf8_text) {
    NS_SAFE_BEGIN
    if (!b) return;
    reinterpret_cast<NeonButtonWidget *>(b)->setText(QString::fromUtf8(utf8_text ? utf8_text : ""));
    NS_SAFE_END("ns_button_set_text")
}

void ns_button_on_click(ns_button *b, ns_void_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!b) return;
    auto *w = reinterpret_cast<NeonButtonWidget *>(b);
    w->onClick = cb;
    w->onClickUd = userdata;
    NS_SAFE_END("ns_button_on_click")
}

ns_widget *ns_button_widget(ns_button *b) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<NeonButtonWidget *>(b)));
}

}  // extern "C"
