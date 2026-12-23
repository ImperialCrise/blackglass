#pragma once

#include "notchmenu.h"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>

#include <algorithm>
#include <cmath>

// Drawing helpers shared by the parts of the notch menu

// Same colors as Theme.qml
inline const QColor TEXT(0xe8, 0xee, 0xed);
inline const QColor MUTED(0x91, 0xa0, 0xa5);
inline const QColor LIT(0xa9, 0xf2, 0xd8);
inline const QColor LIT_DEEP(0x14, 0x30, 0x29);
inline const QColor RAISED(0x16, 0x1e, 0x22);
inline const QColor RAISED_HOVER(0x24, 0x30, 0x36);
inline const QColor STANDBY(0xff, 0xb4, 0x54);
inline const QColor DANGER(0xff, 0x7b, 0x6e);
inline const QColor INK(0x0b, 0x10, 0x13);

inline const double CENTER = NotchMenu::CANVAS_WIDTH / 2.0;
inline const double OPEN_WIDTH = 660;
inline const double LEFT = CENTER - OPEN_WIDTH / 2 + 26;
inline const double RIGHT = CENTER + OPEN_WIDTH / 2 - 26;

inline double smooth(double from, double to, double value)
{
    double t = std::clamp((value - from) / (to - from), 0.0, 1.0);
    return t * t * (3 - 2 * t);
}

inline QColor mix(const QColor& a, const QColor& b, double t)
{
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * t,
                            a.greenF() + (b.greenF() - a.greenF()) * t,
                            a.blueF() + (b.blueF() - a.blueF()) * t,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * t);
}

inline QColor fade(QColor color, double alpha)
{
    color.setAlphaF(color.alphaF() * alpha);
    return color;
}

inline QFont font(int pixels, QFont::Weight weight)
{
    QFont result;
    result.setPixelSize(pixels);
    result.setWeight(weight);
    return result;
}

// A word may be longer in another language: it shrinks a bit instead of overflowing
inline void drawLabel(QPainter& painter, const QRectF& rect, int flags, const QString& text)
{
    const double width = QFontMetricsF(painter.font()).horizontalAdvance(text);
    if (width > rect.width()) {
        QFont smaller = painter.font();
        smaller.setPixelSize(std::max(10, int(smaller.pixelSize() * rect.width() / width)));
        painter.setFont(smaller);
    }
    painter.drawText(rect, flags, text);
}

// Moves towards its target without ever bouncing
inline void glide(double& value, double target, double seconds, double speed)
{
    value += (target - value) * (1 - std::exp(-speed * seconds));
    if (std::abs(target - value) < 0.002) {
        value = target;
    }
}

inline const double MUSIC_ROOM = 64; // what the music adds to the menu
inline const double CARD_SHINE_LENGTH = 1.3;

inline QString delayText(int latency)
{
    return latency < 0 ? QStringLiteral("…") : QString("%1 ms").arg(latency);
}

inline void drawCover(QPainter& painter, const QRectF& rect, const QImage& cover, double radius)
{
    painter.setPen(Qt::NoPen);
    if (cover.isNull()) {
        // A note, for lack of a picture
        painter.setBrush(LIT_DEEP);
        painter.drawRoundedRect(rect, radius, radius);
        const double unit = rect.width() / 20;
        const QPointF c = rect.center();
        painter.setPen(QPen(LIT, 1.6 * unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        painter.drawPolyline(QPolygonF({c + QPointF(-2.6, 3.6) * unit, c + QPointF(-2.6, -4) * unit, c + QPointF(4, -5.4) * unit, c + QPointF(4, 2.2) * unit}));
        painter.setPen(Qt::NoPen);
        painter.setBrush(LIT);
        painter.drawEllipse(c + QPointF(-4.2, 3.8) * unit, 2 * unit, 1.7 * unit);
        painter.drawEllipse(c + QPointF(2.4, 2.4) * unit, 2 * unit, 1.7 * unit);
        return;
    }
    const double scale = painter.worldTransform().m11();
    const QSize size(std::max(1, qRound(rect.width() * scale)), std::max(1, qRound(rect.height() * scale)));
    const QImage fitted = cover.size() == size ? cover : cover.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    QBrush brush(fitted);
    QTransform place = QTransform::fromTranslate(rect.x() - (fitted.width() - size.width()) / 2.0 / scale, rect.y() - (fitted.height() - size.height()) / 2.0 / scale);
    brush.setTransform(place.scale(1 / scale, 1 / scale));
    painter.setBrush(brush);
    painter.drawRoundedRect(rect, radius, radius);
}
