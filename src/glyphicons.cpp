#include "glyphicons.h"

#include <QApplication>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPalette>
#include <QPixmap>

namespace {

// Paints on a 16-unit grid scaled to whatever rectangle it is given.
void paintGlyph(QPainter &p, Glyph glyph, const QColor &color)
{
    QPen pen(color, 1.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);

    switch (glyph) {
    case Glyph::Menu:
        p.drawLine(QPointF(3, 4.5), QPointF(13, 4.5));
        p.drawLine(QPointF(3, 8), QPointF(13, 8));
        p.drawLine(QPointF(3, 11.5), QPointF(13, 11.5));
        break;
    case Glyph::Search:
        p.drawEllipse(QPointF(7, 7), 4, 4);
        p.drawLine(QPointF(10, 10), QPointF(13.5, 13.5));
        break;
    case Glyph::Sidebar:
        p.drawRoundedRect(QRectF(2, 3, 12, 10), 2, 2);
        p.drawLine(QPointF(6.5, 3), QPointF(6.5, 13));
        break;
    case Glyph::Performance: {
        // A short strip chart, the thing the view is full of.
        QPainterPath line;
        line.moveTo(2, 11);
        line.lineTo(5, 8);
        line.lineTo(8, 10);
        line.lineTo(11, 5);
        line.lineTo(14, 7);
        p.drawPath(line);
        p.drawLine(QPointF(2, 13.5), QPointF(14, 13.5));
        break;
    }
    case Glyph::Apps:
        p.drawRoundedRect(QRectF(2.5, 2.5, 4.5, 4.5), 1.2, 1.2);
        p.drawRoundedRect(QRectF(9, 2.5, 4.5, 4.5), 1.2, 1.2);
        p.drawRoundedRect(QRectF(2.5, 9, 4.5, 4.5), 1.2, 1.2);
        p.drawRoundedRect(QRectF(9, 9, 4.5, 4.5), 1.2, 1.2);
        break;
    case Glyph::Services:
        // Stacked layers: units running underneath everything else.
        p.drawRoundedRect(QRectF(2.5, 2.5, 11, 3.5), 1.2, 1.2);
        p.drawRoundedRect(QRectF(2.5, 7, 11, 3.5), 1.2, 1.2);
        p.drawLine(QPointF(2.5, 13), QPointF(13.5, 13));
        break;
    case Glyph::Startup: {
        // A power symbol: what runs when the session powers up.
        p.drawArc(QRectF(3, 3.5, 10, 10), 120 * 16, 300 * 16);
        p.drawLine(QPointF(8, 2), QPointF(8, 8));
        break;
    }
    case Glyph::Users:
        p.drawEllipse(QPointF(8, 5.5), 2.8, 2.8);
        p.drawArc(QRectF(3, 10, 10, 8), 0, 180 * 16);
        break;
    }
}

class GlyphEngine final : public QIconEngine
{
public:
    explicit GlyphEngine(Glyph glyph)
        : m_glyph(glyph)
    {
    }

    void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode,
               QIcon::State) override
    {
        // Read at paint time, so the icon follows palette changes with no
        // re-creation by its owner.
        const QPalette pal = QApplication::palette();
        QColor color = pal.color(mode == QIcon::Disabled ? QPalette::Disabled
                                                         : QPalette::Active,
                                 QPalette::WindowText);
        if (mode == QIcon::Disabled) {
            color.setAlpha(110);
        }
        painter->save();
        painter->setRenderHint(QPainter::Antialiasing);
        painter->translate(rect.topLeft());
        painter->scale(rect.width() / 16.0, rect.height() / 16.0);
        paintGlyph(*painter, m_glyph, color);
        painter->restore();
    }

    QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }

    QPixmap scaledPixmap(const QSize &size, QIcon::Mode mode, QIcon::State state,
                         qreal scale) override
    {
        QPixmap pixmap(size * scale);
        pixmap.setDevicePixelRatio(scale);
        pixmap.fill(Qt::transparent);
        QPainter painter(&pixmap);
        paint(&painter, QRect(QPoint(0, 0), size), mode, state);
        return pixmap;
    }

    QIconEngine *clone() const override { return new GlyphEngine(m_glyph); }

    QString key() const override { return QStringLiteral("qtmonitor-glyph"); }

private:
    Glyph m_glyph;
};

} // namespace

QIcon glyphIcon(Glyph glyph)
{
    return QIcon(new GlyphEngine(glyph));
}
