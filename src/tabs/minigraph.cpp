#include "minigraph.h"

#include <QPainter>
#include <QPainterPath>

#include <cmath>

#include "../settings.h"

namespace {

// As in HistoryGraph, after Mission Center's graph widget.
constexpr double kCornerRadius = 7.0;
constexpr int kGridAlpha = 51;
constexpr int kFillAlpha = 100;
constexpr double kIdealColumnWidth = 60.0;

} // namespace

MiniGraph::MiniGraph(int historySeconds, QWidget *parent)
    : QWidget(parent)
    , m_historySeconds(historySeconds)
    , m_capacity(Settings::instance().sampleCount(historySeconds))
{
    // Fill available horizontal space like the other graphs; height stays
    // fixed so grid rows keep a uniform, square-ish feel.
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

    connect(&Settings::instance(), &Settings::pollIntervalChanged, this,
            [this] { applySampleCapacity(); });
}

void MiniGraph::applySampleCapacity()
{
    m_capacity = Settings::instance().sampleCount(m_historySeconds);
    if (m_values.size() > m_capacity) {
        m_values.remove(m_capacity, m_values.size() - m_capacity);
    }
    update();
}

void MiniGraph::setAutoScale(bool enabled)
{
    if (m_autoScale == enabled) {
        return;
    }
    m_autoScale = enabled;
    // The stored values mean something different in each mode, so anything
    // already buffered would plot as nonsense at the new scale.
    m_values.clear();
    update();
}

void MiniGraph::setColor(const QColor &color)
{
    m_color = color;
    update();
}

void MiniGraph::setGridVisible(bool visible)
{
    m_gridVisible = visible;
    update();
}

void MiniGraph::pushValue(double percent)
{
    ++m_samplesPushed;
    m_values.prepend(m_autoScale ? qMax(0.0, percent) : qBound(0.0, percent, 100.0));
    if (m_values.size() > m_capacity) {
        m_values.removeLast();
    }
    update();
}

QSize MiniGraph::sizeHint() const
{
    return {96, 64};
}

QSize MiniGraph::minimumSizeHint() const
{
    return {64, 48};
}

void MiniGraph::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF area = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    const QColor base = m_color.isValid() ? m_color : palette().color(QPalette::Highlight);

    QPainterPath frame;
    frame.addRoundedRect(area, kCornerRadius, kCornerRadius);
    painter.save();
    painter.setClipPath(frame);

    const double stepX = area.width() / qMax(1, m_capacity - 1);

    if (m_gridVisible) {
        QColor gridColor = base;
        gridColor.setAlpha(kGridAlpha);
        painter.setPen(QPen(gridColor, 1));
        const int rows = area.height() >= 80 ? 4 : 2;
        for (int i = 1; i < rows; ++i) {
            const double y = area.top() + area.height() * i / rows;
            painter.drawLine(QPointF(area.left(), y), QPointF(area.right(), y));
        }
        const int columns = qMax(1, qRound(area.width() / kIdealColumnWidth));
        const double columnWidth = area.width() / columns;
        const double phase = std::fmod(double(m_samplesPushed) * stepX, columnWidth);
        for (double x = area.right() - phase; x > area.left(); x -= columnWidth) {
            painter.drawLine(QPointF(x, area.top()), QPointF(x, area.bottom()));
        }
    }

    if (m_values.size() >= 2) {
        // A flat-zero window must not divide by zero, and must stay flat
        // rather than snapping to full height.
        double scale = 100.0;
        if (m_autoScale) {
            scale = 0.0;
            for (double value : m_values) {
                scale = qMax(scale, value);
            }
            if (scale <= 0.0) {
                scale = 1.0;
            }
        }

        QPainterPath line;
        for (int i = 0; i < m_values.size(); ++i) {
            const double x = area.right() - i * stepX;
            const double y = area.bottom() - (m_values.at(i) / scale) * area.height();
            if (i == 0) {
                line.moveTo(x, y);
            } else {
                line.lineTo(x, y);
            }
        }
        QPainterPath fill = line;
        fill.lineTo(area.right() - (m_values.size() - 1) * stepX, area.bottom() + 1);
        fill.lineTo(area.right(), area.bottom() + 1);
        fill.closeSubpath();

        QColor fillColor = base;
        fillColor.setAlpha(kFillAlpha);
        painter.fillPath(fill, fillColor);
        painter.setPen(QPen(base, 1.0));
        painter.drawPath(line);
    }
    painter.restore();

    painter.setPen(QPen(base, 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(frame);
}
