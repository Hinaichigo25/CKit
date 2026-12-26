#include "neonstyle_priv.h"

#include <QBrush>
#include <QCursor>
#include <QEvent>
#include <QFontMetrics>
#include <QLinearGradient>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>
#include <QPolygonF>
#include <QResizeEvent>
#include <QToolTip>
#include <QWidget>

#include <algorithm>
#include <vector>

namespace {

// ---------------------------------------------------------------- Platinum titlebar

class PlatinumTitleBarWidget final : public QWidget {
public:
    QString title;

    explicit PlatinumTitleBarWidget(const QString &t) : title(t) {
        setFixedHeight(26);
    }

protected:
    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const QRectF tb(0.0, 0.0, static_cast<double>(width()), static_cast<double>(height()) - 2.0);
        p.fillRect(tb, nsColor("#240d38"));

        // Classic Mac horizontal pinstripes
        for (int y = 3; y < static_cast<int>(tb.bottom()) - 2; y += 3) {
            p.setPen(QPen(nsColor("#9468bf", 160), 1.0));
            p.drawLine(QPointF(24.0, y), QPointF(tb.right() - 42.0, y));
            p.setPen(QPen(nsColor("#08020d", 200), 1.0));
            p.drawLine(QPointF(24.0, y + 1), QPointF(tb.right() - 42.0, y + 1));
        }

        // Left close box & right zoom / window-shade boxes
        nsDrawBevel(p, QRectF(4.0, 5.0, 13.0, 13.0), nsColor("#31144a"), nsColor("#c9a8f0"), nsColor("#07020d"));
        nsDrawBevel(p, QRectF(tb.right() - 33.0, 5.0, 13.0, 13.0), nsColor("#31144a"), nsColor("#c9a8f0"), nsColor("#07020d"));
        nsDrawBevel(p, QRectF(tb.right() - 17.0, 5.0, 13.0, 13.0), nsColor("#31144a"), nsColor("#c9a8f0"), nsColor("#07020d"));
        p.setPen(QPen(nsColor("#c9a8f0"), 1.0));
        p.drawLine(QPointF(tb.right() - 15.0, 10.0), QPointF(tb.right() - 6.0, 10.0));
        p.drawLine(QPointF(tb.right() - 15.0, 13.0), QPointF(tb.right() - 6.0, 13.0));

        // Centered solid title box
        const QFont tf = nsUiFont(13, true);
        const QString padded = QStringLiteral(" %1 ").arg(title);
        const double tw = static_cast<double>(QFontMetrics(tf).horizontalAdvance(padded)) + 14.0;
        const QRectF ttlBox(tb.center().x() - tw / 2.0, 2.0, tw, tb.height() - 4.0);
        p.fillRect(ttlBox, nsColor("#240d38"));
        p.setFont(tf);
        p.setPen(nsColor("#f4e8ff"));
        p.drawText(ttlBox, Qt::AlignCenter, padded);

        p.setPen(QPen(nsColor("#522a78"), 1.2));
        p.drawLine(QPointF(0.0, tb.bottom() + 1.0), QPointF(tb.right(), tb.bottom() + 1.0));
        NS_SAFE_END("PlatinumTitleBar::paintEvent")
    }
};

// ---------------------------------------------------------------- facet list

constexpr double kFacetPad = 4.0;
constexpr double kScrollW = 16.0;

struct FacetRowData {
    QString label;
    QString count;
    double fraction = 0.0;
    bool selected = false;
    QString tip;
    QString ink;
};

void drawMacScrollbar(QPainter &p, const QRectF &bar) {
    nsDrawBevel(p, bar, nsColor("#0b1229"), nsColor("#5a76ba"), nsColor("#03060f"), true, 1.1, 1.2);
    if (bar.height() < 36.0) return;

    const QRectF up(bar.x() + 1.0, bar.y() + 1.0, bar.width() - 2.0, 15.0);
    const QRectF dn(bar.x() + 1.0, bar.bottom() - 16.0, bar.width() - 2.0, 15.0);
    nsDrawBevel(p, up, nsColor("#1c3269"), nsColor("#7ba3ff"), nsColor("#050c1f"));
    nsDrawBevel(p, dn, nsColor("#1c3269"), nsColor("#7ba3ff"), nsColor("#050c1f"));

    p.setPen(Qt::NoPen);
    p.setBrush(nsColor("#dce8ff"));
    QPolygonF upTri, dnTri;
    upTri << QPointF(up.center().x(), up.y() + 4.0)
          << QPointF(up.x() + 3.0, up.bottom() - 4.0)
          << QPointF(up.right() - 3.0, up.bottom() - 4.0);
    dnTri << QPointF(dn.center().x(), dn.bottom() - 4.0)
          << QPointF(dn.x() + 3.0, dn.y() + 4.0)
          << QPointF(dn.right() - 3.0, dn.y() + 4.0);
    p.drawPolygon(upTri);
    p.drawPolygon(dnTri);

    const double avail = dn.top() - up.bottom() - 4.0;
    if (avail >= 16.0) {
        const double th = std::min(30.0, avail);
        const QRectF thumb(bar.x() + 1.0, up.bottom() + 2.0, bar.width() - 2.0, th);
        nsDrawBevel(p, thumb, nsColor("#254591"), nsColor("#8cb0ff"), nsColor("#071029"));
        p.setPen(QPen(nsColor("#96CBFE"), 1.0));
        for (int g = -4; g <= 4; g += 3) {
            p.drawLine(QPointF(thumb.x() + 3.0, thumb.center().y() + g),
                       QPointF(thumb.right() - 3.0, thumb.center().y() + g));
        }
    }
}

class FacetListWidget final : public QWidget {
public:
    std::vector<FacetRowData> rows;
    int hover = -1;
    ns_index_cb onClick = nullptr;
    void *onClickUd = nullptr;
    ns_menu_cb onMenu = nullptr;
    void *onMenuUd = nullptr;

    FacetListWidget() {
        setMouseTracking(true);
        setCursor(QCursor(Qt::PointingHandCursor));
        setFixedHeight(0);
    }

    void setRows(const ns_facet_row *inRows, size_t count) {
        rows.clear();
        rows.reserve(count);
        for (size_t i = 0; i < count; i++) {
            FacetRowData r;
            r.label = QString::fromUtf8(inRows[i].label ? inRows[i].label : "");
            r.count = QString::fromUtf8(inRows[i].count ? inRows[i].count : "");
            r.fraction = inRows[i].fraction;
            r.selected = inRows[i].selected;
            r.tip = QString::fromUtf8(inRows[i].tip ? inRows[i].tip : "");
            r.ink = QString::fromUtf8(inRows[i].ink ? inRows[i].ink : "");
            rows.push_back(std::move(r));
        }
        hover = -1;
        setFixedHeight(rows.empty() ? 0 : static_cast<int>(rows.size()) * NS_FACET_ROW_H + static_cast<int>(2 * kFacetPad));
        update();
    }

    int rowAt(double y) const {
        const int i = static_cast<int>(y - kFacetPad) / NS_FACET_ROW_H;
        return (y >= kFacetPad && i >= 0 && i < static_cast<int>(rows.size())) ? i : -1;
    }

protected:
    void mouseMoveEvent(QMouseEvent *event) override {
        NS_SAFE_BEGIN
        const int i = rowAt(event->position().y());
        if (i != hover) {
            hover = i;
            update();
            if (i >= 0 && !rows[static_cast<size_t>(i)].tip.isEmpty()) {
                QToolTip::showText(event->globalPosition().toPoint(),
                                   rows[static_cast<size_t>(i)].tip, this);
            } else {
                QToolTip::hideText();
            }
        }
        NS_SAFE_END("FacetList::mouseMoveEvent")
    }

    void leaveEvent(QEvent *) override {
        NS_SAFE_BEGIN
        hover = -1;
        update();
        NS_SAFE_END("FacetList::leaveEvent")
    }

    void mousePressEvent(QMouseEvent *event) override {
        NS_SAFE_BEGIN
        if (event->position().x() >= static_cast<double>(width()) - kScrollW - 4.0) return;
        const int i = rowAt(event->position().y());
        if (i < 0) return;
        if (event->button() == Qt::LeftButton && onClick) {
            onClick(i, onClickUd);
        } else if (event->button() == Qt::RightButton && onMenu) {
            const QPoint gp = event->globalPosition().toPoint();
            onMenu(i, gp.x(), gp.y(), onMenuUd);
        }
        NS_SAFE_END("FacetList::mousePressEvent")
    }

    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        if (rows.empty()) return;
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);

        const double w = static_cast<double>(width());
        const double h = static_cast<double>(height());
        const QRectF listBox(0.5, 0.5, w - 1.0, h - 1.0);
        nsDrawBevel(p, listBox, nsColor("#07112b"), nsColor("#5e7bc4"), nsColor("#02050d"), true, 1.4, 1.6);

        drawMacScrollbar(p, QRectF(listBox.right() - kScrollW - 2.0, listBox.y() + 2.0,
                                   kScrollW, listBox.height() - 4.0));

        const double countW = 40.0;
        const double rowW = w - 2.0 * kFacetPad - kScrollW - 4.0;
        const QFont ui13 = nsUiFont(13);
        const QFont ui13b = nsUiFont(13, true);
        const QFontMetrics fm(ui13);

        for (size_t idx = 0; idx < rows.size(); idx++) {
            const int i = static_cast<int>(idx);
            const FacetRowData &row = rows[idx];
            const double y = kFacetPad + static_cast<double>(i * NS_FACET_ROW_H);
            const QRectF r(kFacetPad, y + 2.0, rowW, static_cast<double>(NS_FACET_ROW_H) - 4.0);
            const QRectF labelBox(kFacetPad + 26.0, r.y(), rowW - 26.0 - countW - 8.0, r.height());

            if (row.selected) {
                QLinearGradient fg(r.topLeft(), r.topRight());
                fg.setColorAt(0.0, nsColor("#1c54d4"));
                fg.setColorAt(1.0, nsColor("#0d2154"));
                p.setBrush(fg);
                p.setPen(QPen(nsColor(NS_BLUE), 1.2));
                p.drawRect(r);
                nsDrawHeart(p, r.x() + 14.0, r.center().y(), 3.6, nsColor(NS_SOFTBLUE), true);
            } else if (i == hover) {
                p.fillRect(r, nsColor("#0d1a3d"));
            }

            if (row.fraction > 0.0 && !row.selected) {
                const double barW = (rowW - 64.0) * std::min(1.0, row.fraction);
                p.fillRect(QRectF(kFacetPad + 8.0, r.y() + 2.0, barW, r.height() - 4.0),
                           nsColor(i == hover ? "#1b2e63" : "#13214a"));
            }

            p.setFont(row.selected ? ui13b : ui13);
            const QString text = fm.elidedText(row.label, Qt::ElideRight,
                                               static_cast<int>(labelBox.width() - 4.0));
            if (row.selected) {
                p.setPen(nsColor(NS_WHITE));
            } else {
                p.setPen(nsColor(row.ink.isEmpty() ? QStringLiteral(NS_TEXT) : row.ink));
            }
            p.drawText(labelBox, Qt::AlignLeft | Qt::AlignVCenter, text);

            p.setFont(nsMonoFont(11, row.selected));
            p.setPen(nsColor(row.selected ? NS_WHITE : NS_SOFTBLUE));
            p.drawText(QRectF(r.right() - countW - 10.0, r.y(), countW, r.height()),
                       Qt::AlignRight | Qt::AlignVCenter, row.count);
        }
        NS_SAFE_END("FacetList::paintEvent")
    }
};

// ---------------------------------------------------------------- chips (consistent green + yellow keys)

constexpr double kChipH = 25.0;

struct ChipData {
    QString key;
    QString value;
    QString ink;
    bool closable = false;
};

struct ChipBox {
    double x, y, w, h;
};

class ChipFlowWidget final : public QWidget {
public:
    std::vector<ChipData> chips;
    std::vector<ChipBox> boxes;
    bool mono = false;
    bool wrap = true;
    ns_index_cb onClick = nullptr;
    void *onClickUd = nullptr;
    ns_index_cb onClose = nullptr;
    void *onCloseUd = nullptr;
    ns_menu_cb onMenu = nullptr;
    void *onMenuUd = nullptr;

    ChipFlowWidget(bool isMono, bool isWrap) : mono(isMono), wrap(isWrap) {
        setCursor(QCursor(Qt::PointingHandCursor));
    }

    QFont chipFont() const { return mono ? nsMonoFont(12, true) : nsUiFont(13, true); }

    double chipWidth(const ChipData &c) const {
        const QFontMetrics fm(chipFont());
        double w = static_cast<double>(fm.horizontalAdvance(c.key + c.value)) + 28.0;
        if (c.closable) w += static_cast<double>(fm.horizontalAdvance(QStringLiteral(" \u00d7")));
        return w;
    }

    double layoutChips(double maxW) {
        boxes.clear();
        double x = 0.0;
        double y = 0.0;
        for (const auto &c : chips) {
            const double w = chipWidth(c);
            if (wrap && x > 0.0 && x + w > maxW) {
                x = 0.0;
                y += kChipH + 5.0;
            }
            boxes.push_back(ChipBox{x, y, w, kChipH});
            x += w + 8.0;
        }
        return chips.empty() ? 0.0 : (y + kChipH + 2.0);
    }

    double naturalWidth() const {
        double total = 0.0;
        for (const auto &c : chips) total += chipWidth(c) + 8.0;
        return total;
    }

    void setChips(const ns_chip *inChips, size_t count) {
        chips.clear();
        chips.reserve(count);
        for (size_t i = 0; i < count; i++) {
            ChipData c;
            c.key = QString::fromUtf8(inChips[i].key ? inChips[i].key : "");
            c.value = QString::fromUtf8(inChips[i].value ? inChips[i].value : "");
            c.ink = QString::fromUtf8(inChips[i].ink ? inChips[i].ink : "");
            c.closable = inChips[i].closable;
            chips.push_back(std::move(c));
        }
        if (wrap) {
            const double h = layoutChips(static_cast<double>(std::max(100, width())));
            setFixedHeight(static_cast<int>(h));
        } else {
            layoutChips(1e9);
            setFixedHeight(chips.empty() ? 0 : static_cast<int>(kChipH + 2.0));
            setFixedWidth(static_cast<int>(naturalWidth()));
        }
        setVisible(!chips.empty());
        update();
    }

protected:
    void resizeEvent(QResizeEvent *) override {
        NS_SAFE_BEGIN
        if (wrap) {
            const int h = static_cast<int>(layoutChips(static_cast<double>(width())));
            if (h != height()) setFixedHeight(h);
        }
        NS_SAFE_END("ChipFlow::resizeEvent")
    }

    void mousePressEvent(QMouseEvent *event) override {
        NS_SAFE_BEGIN
        const double x = event->position().x();
        const double y = event->position().y();
        for (size_t idx = 0; idx < boxes.size(); idx++) {
            const auto &b = boxes[idx];
            if (x >= b.x && x <= b.x + b.w && y >= b.y && y <= b.y + b.h) {
                const int i = static_cast<int>(idx);
                if (event->button() != Qt::LeftButton) {
                    if (event->button() == Qt::RightButton && onMenu) {
                        const QPoint gp = event->globalPosition().toPoint();
                        onMenu(i, gp.x(), gp.y(), onMenuUd);
                    }
                } else if (chips[idx].closable && x >= b.x + b.w - 18.0) {
                    if (onClose) onClose(i, onCloseUd);
                } else if (onClick) {
                    onClick(i, onClickUd);
                }
                return;
            }
        }
        NS_SAFE_END("ChipFlow::mousePressEvent")
    }

    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        const QFont font = chipFont();
        p.setFont(font);
        const QFontMetrics fm(font);

        for (size_t i = 0; i < boxes.size() && i < chips.size(); i++) {
            const auto &b = boxes[i];
            const auto &c = chips[i];
            const QRectF cr(b.x + 0.5, b.y + 0.5, b.w - 1.0, b.h - 1.0);
            nsDrawBevel(p, cr, nsColor("#122e15"), nsColor(NS_STR), nsColor("#040d05"), false);

            p.setPen(Qt::NoPen);
            p.setBrush(c.key.isEmpty() ? nsColor(NS_STR) : nsColor(NS_GOLD));
            p.drawEllipse(QPointF(cr.x() + 11.0, cr.center().y()), 2.6, 2.6);

            double x = cr.x() + 18.0;
            const int flags = Qt::AlignLeft | Qt::AlignVCenter;
            if (!c.key.isEmpty()) {
                p.setPen(nsColor(NS_GOLD));
                const double kw = static_cast<double>(fm.horizontalAdvance(c.key));
                p.drawText(QRectF(x, cr.y(), kw + 2.0, cr.height()), flags, c.key);
                x += kw;
            }
            p.setPen(nsColor(c.ink.isEmpty() ? QStringLiteral(NS_TAG) : c.ink));
            const double vw = static_cast<double>(fm.horizontalAdvance(c.value));
            p.drawText(QRectF(x, cr.y(), vw + 4.0, cr.height()), flags, c.value);
            x += vw;
            if (c.closable) {
                p.setPen(nsColor(NS_DIM));
                p.drawText(QRectF(x, cr.y(), cr.right() - x, cr.height()), flags, QStringLiteral(" \u00d7"));
            }
        }
        NS_SAFE_END("ChipFlow::paintEvent")
    }
};

// ---------------------------------------------------------------- seek track (segmented rainbow + Mac grooved thumb)

class SeekTrackWidget final : public QWidget {
public:
    double duration = 0.0;
    double position = 0.0;
    std::vector<double> marks;
    int current = -1;
    ns_seek_cb onSeek = nullptr;
    void *onSeekUd = nullptr;

    SeekTrackWidget() {
        setFixedHeight(22);
        setCursor(QCursor(Qt::PointingHandCursor));
    }

protected:
    void mousePressEvent(QMouseEvent *event) override {
        NS_SAFE_BEGIN
        if (duration > 0.0 && onSeek) {
            const double f = std::max(0.0, std::min(1.0,
                event->position().x() / static_cast<double>(std::max(1, width()))));
            onSeek(f * duration, onSeekUd);
        }
        NS_SAFE_END("SeekTrack::mousePressEvent")
    }

    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const double w = static_cast<double>(width());
        const double cy = static_cast<double>(height()) / 2.0;
        const double trackH = 12.0;
        const QRectF track(7.0, cy - trackH / 2.0, std::max(14.0, w - 14.0), trackH);

        nsDrawBevel(p, track.adjusted(-1.0, -1.0, 1.0, 1.0),
                    nsColor("#09040f"), nsColor("#5a377d"), nsColor("#020105"), true);

        if (duration > 0.0) {
            const double frac = std::max(0.0, std::min(1.0, position / duration));
            const double px = track.x() + track.width() * frac;
            const double fillW = px - track.x();
            const char *const rb[6] = {"#ff1493", "#FF6400", "#FBDE2D", "#61CE3C", "#4c83ff", "#a442ff"};
            if (fillW > 2.0) {
                const int totalSegs = 24;
                const double segPitch = track.width() / totalSegs;
                const double segW = std::max(2.0, segPitch - 2.0);
                for (int i = 0; i < totalSegs; i++) {
                    const double sx = track.x() + 1.0 + i * segPitch;
                    if (sx + 1.0 >= px) break;
                    const double drawW = std::min(segW, px - sx);
                    const int ci = std::min(5, (i * 6) / totalSegs);
                    p.fillRect(QRectF(sx, track.y() + 1.0, drawW, trackH - 2.0), nsColor(rb[ci]));
                }
            }
            for (size_t i = 0; i < marks.size(); i++) {
                const double mf = std::max(0.0, std::min(1.0, marks[i] / duration));
                const double mx = track.x() + track.width() * mf;
                p.fillRect(QRectF(mx - 1.0, track.y(), 2.0, trackH),
                           static_cast<int>(i) == current ? nsColor(NS_GOLD) : QColor(255, 255, 255, 130));
            }
            const QRectF knob(px - 6.0, cy - 9.0, 12.0, 18.0);
            nsDrawBevel(p, knob, nsColor(NS_GOLD), nsColor("#fff7b0"), nsColor("#6b5900"));
            p.setPen(QPen(nsColor("#6b5900"), 1.0));
            p.drawLine(QPointF(px - 2.0, knob.y() + 4.0), QPointF(px - 2.0, knob.bottom() - 4.0));
            p.drawLine(QPointF(px + 2.0, knob.y() + 4.0), QPointF(px + 2.0, knob.bottom() - 4.0));
        }
        NS_SAFE_END("SeekTrack::paintEvent")
    }
};

// ---------------------------------------------------------------- key hints (K3 sculpted keycaps)

constexpr double kHintLineH = 22.0;

struct HintPart {
    QString text;
    bool key = false;
};

struct PlacedHint {
    double x, y;
    HintPart part;
};

std::vector<HintPart> parseHintParts(const QString &spec) {
    std::vector<HintPart> out;
    int i = 0;
    QString text;
    while (i < spec.size()) {
        if (spec[i] == QChar('[')) {
            const int e = spec.indexOf(QChar(']'), i);
            if (e > i) {
                if (!text.isEmpty()) {
                    out.push_back(HintPart{text, false});
                    text.clear();
                }
                out.push_back(HintPart{spec.mid(i + 1, e - i - 1), true});
                i = e + 1;
                continue;
            }
        }
        text.append(spec[i]);
        i++;
    }
    if (!text.isEmpty()) out.push_back(HintPart{text, false});
    return out;
}

class HintLineWidget final : public QWidget {
public:
    std::vector<HintPart> parts;
    int px = 12;

    HintLineWidget(const QString &spec, int fontPx)
        : parts(parseHintParts(spec)), px(fontPx > 0 ? fontPx : 12) {
        setMinimumHeight(static_cast<int>(kHintLineH));
    }

    std::vector<HintPart> wordsOf() const {
        std::vector<HintPart> out;
        for (const auto &part : parts) {
            if (part.key) {
                out.push_back(part);
            } else {
                QString word;
                for (QChar c : part.text) {
                    word.append(c);
                    if (c == QChar(' ')) {
                        out.push_back(HintPart{word, false});
                        word.clear();
                    }
                }
                if (!word.isEmpty()) out.push_back(HintPart{word, false});
            }
        }
        return out;
    }

    std::vector<PlacedHint> place(double maxW) const {
        std::vector<PlacedHint> out;
        const QFontMetrics fm(nsUiFont(px));
        double x = 0.0;
        double y = 0.0;
        for (const auto &w : wordsOf()) {
            const double ww = w.key
                ? (nsHintWidth(w.text) + 3.0)
                : static_cast<double>(fm.horizontalAdvance(w.text));
            if (x > 0.0 && x + ww > maxW && !(!w.key && w.text == QStringLiteral(" "))) {
                x = 0.0;
                y += kHintLineH;
            }
            out.push_back(PlacedHint{x, y, w});
            x += ww;
        }
        return out;
    }

    int heightFor(double maxW) const {
        double bottom = 0.0;
        for (const auto &p : place(maxW)) {
            bottom = std::max(bottom, p.y + kHintLineH);
        }
        return static_cast<int>(bottom);
    }

    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override {
        return heightFor(static_cast<double>(w));
    }

protected:
    void resizeEvent(QResizeEvent *) override {
        NS_SAFE_BEGIN
        setMinimumHeight(heightFor(static_cast<double>(width())));
        NS_SAFE_END("HintLine::resizeEvent")
    }

    void paintEvent(QPaintEvent *) override {
        NS_SAFE_BEGIN
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::TextAntialiasing, true);
        const QColor faceCol = nsColor("#dfd4eb");
        const QColor inkCol = nsColor("#160824");
        const QColor txtCol = nsColor(NS_SNIP);
        const QFont f = nsUiFont(px);
        for (const auto &item : place(static_cast<double>(width()))) {
            if (item.part.key) {
                nsDrawKeyCap(p, item.x, item.y + kHintLineH / 2.0, item.part.text, faceCol, inkCol);
            } else {
                p.setFont(f);
                p.setPen(txtCol);
                p.drawText(QRectF(item.x, item.y, 400.0, kHintLineH),
                           Qt::AlignLeft | Qt::AlignVCenter, item.part.text);
            }
        }
        NS_SAFE_END("HintLine::paintEvent")
    }
};

}  // namespace

extern "C" {

ns_titlebar *ns_titlebar_create(const char *utf8_title) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_titlebar *>(
        new PlatinumTitleBarWidget(QString::fromUtf8(utf8_title ? utf8_title : "")));
    NS_SAFE_END("ns_titlebar_create")
    return nullptr;
}

void ns_titlebar_set_title(ns_titlebar *tb, const char *utf8_title) {
    NS_SAFE_BEGIN
    if (!tb) return;
    auto *w = reinterpret_cast<PlatinumTitleBarWidget *>(tb);
    w->title = QString::fromUtf8(utf8_title ? utf8_title : "");
    w->update();
    NS_SAFE_END("ns_titlebar_set_title")
}

ns_widget *ns_titlebar_widget(ns_titlebar *tb) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<PlatinumTitleBarWidget *>(tb)));
}

ns_facet_list *ns_facet_list_create(void) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_facet_list *>(new FacetListWidget());
    NS_SAFE_END("ns_facet_list_create")
    return nullptr;
}

void ns_facet_list_set_rows(ns_facet_list *f, const ns_facet_row *rows, size_t count) {
    NS_SAFE_BEGIN
    if (!f) return;
    reinterpret_cast<FacetListWidget *>(f)->setRows(rows, count);
    NS_SAFE_END("ns_facet_list_set_rows")
}

void ns_facet_list_on_click(ns_facet_list *f, ns_index_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!f) return;
    auto *w = reinterpret_cast<FacetListWidget *>(f);
    w->onClick = cb;
    w->onClickUd = userdata;
    NS_SAFE_END("ns_facet_list_on_click")
}

void ns_facet_list_on_menu(ns_facet_list *f, ns_menu_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!f) return;
    auto *w = reinterpret_cast<FacetListWidget *>(f);
    w->onMenu = cb;
    w->onMenuUd = userdata;
    NS_SAFE_END("ns_facet_list_on_menu")
}

ns_widget *ns_facet_list_widget(ns_facet_list *f) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<FacetListWidget *>(f)));
}

ns_chip_flow *ns_chip_flow_create(bool mono, bool wrap) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_chip_flow *>(new ChipFlowWidget(mono, wrap));
    NS_SAFE_END("ns_chip_flow_create")
    return nullptr;
}

void ns_chip_flow_set_chips(ns_chip_flow *c, const ns_chip *chips, size_t count) {
    NS_SAFE_BEGIN
    if (!c) return;
    reinterpret_cast<ChipFlowWidget *>(c)->setChips(chips, count);
    NS_SAFE_END("ns_chip_flow_set_chips")
}

void ns_chip_flow_on_click(ns_chip_flow *c, ns_index_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!c) return;
    auto *w = reinterpret_cast<ChipFlowWidget *>(c);
    w->onClick = cb;
    w->onClickUd = userdata;
    NS_SAFE_END("ns_chip_flow_on_click")
}

void ns_chip_flow_on_close(ns_chip_flow *c, ns_index_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!c) return;
    auto *w = reinterpret_cast<ChipFlowWidget *>(c);
    w->onClose = cb;
    w->onCloseUd = userdata;
    NS_SAFE_END("ns_chip_flow_on_close")
}

void ns_chip_flow_on_menu(ns_chip_flow *c, ns_menu_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!c) return;
    auto *w = reinterpret_cast<ChipFlowWidget *>(c);
    w->onMenu = cb;
    w->onMenuUd = userdata;
    NS_SAFE_END("ns_chip_flow_on_menu")
}

ns_widget *ns_chip_flow_widget(ns_chip_flow *c) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<ChipFlowWidget *>(c)));
}

ns_seek_track *ns_seek_track_create(void) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_seek_track *>(new SeekTrackWidget());
    NS_SAFE_END("ns_seek_track_create")
    return nullptr;
}

void ns_seek_track_set_state(ns_seek_track *t, double duration, double position) {
    NS_SAFE_BEGIN
    if (!t) return;
    auto *w = reinterpret_cast<SeekTrackWidget *>(t);
    w->duration = duration;
    w->position = position;
    w->update();
    NS_SAFE_END("ns_seek_track_set_state")
}

void ns_seek_track_set_marks(ns_seek_track *t, const double *marks, size_t count, int current) {
    NS_SAFE_BEGIN
    if (!t) return;
    auto *w = reinterpret_cast<SeekTrackWidget *>(t);
    w->marks.assign(marks, marks + count);
    w->current = current;
    w->update();
    NS_SAFE_END("ns_seek_track_set_marks")
}

void ns_seek_track_on_seek(ns_seek_track *t, ns_seek_cb cb, void *userdata) {
    NS_SAFE_BEGIN
    if (!t) return;
    auto *w = reinterpret_cast<SeekTrackWidget *>(t);
    w->onSeek = cb;
    w->onSeekUd = userdata;
    NS_SAFE_END("ns_seek_track_on_seek")
}

ns_widget *ns_seek_track_widget(ns_seek_track *t) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<SeekTrackWidget *>(t)));
}

ns_hint_line *ns_hint_line_create(const char *utf8_spec, int px) {
    NS_SAFE_BEGIN
    return reinterpret_cast<ns_hint_line *>(
        new HintLineWidget(QString::fromUtf8(utf8_spec ? utf8_spec : ""), px));
    NS_SAFE_END("ns_hint_line_create")
    return nullptr;
}

ns_widget *ns_hint_line_widget(ns_hint_line *h) {
    return reinterpret_cast<ns_widget *>(static_cast<QWidget *>(reinterpret_cast<HintLineWidget *>(h)));
}

}  // extern "C"
