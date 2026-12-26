#ifndef CKIT_NEONSTYLE_PRIV_H
#define CKIT_NEONSTYLE_PRIV_H

#include "../neonstyle.h"

#include <QColor>
#include <QFont>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <exception>

void nsReportError(const char *where, const char *msg) noexcept;

#define NS_SAFE_BEGIN try {
#define NS_SAFE_END(where)                                         \
    } catch (const std::exception &e) {                            \
        nsReportError((where), e.what());                          \
    } catch (...) {                                                \
        nsReportError((where), "unknown C++ exception");           \
    }

QColor nsColor(const char *hex, int alpha = 255);
QColor nsColor(const QString &hex, int alpha = 255);
QFont nsUiFont(int px, bool bold = false);
QFont nsMonoFont(int px, bool bold = false);
double nsHintWidth(const QString &hint);
void nsDrawBevel(QPainter &p, const QRectF &r, const QColor &fill, const QColor &hi,
                 const QColor &lo, bool sunken = false, double hiW = 1.4, double loW = 1.7);
void nsDrawSparkle(QPainter &p, double cx, double cy, double r, const QColor &c);
void nsDrawHeart(QPainter &p, double cx, double cy, double r, const QColor &c, bool filled);
void nsDrawKeyCap(QPainter &p, double x, double cy, const QString &hint,
                  const QColor &faceCol, const QColor &inkCol);

#endif /* CKIT_NEONSTYLE_PRIV_H */
