#include "historygraph.h"

#include <QPainter>
#include <QPainterPath>

#include <cmath>

#include "../settings.h"
#include "theming.h"

namespace {

// Rounds an axis maximum up to a step a reader can divide in their head. The
// ladder is binary for byte rates (so labels land on 512 KiB/s, not 500) and
// decimal otherwise.
double niceCeiling(double value, bool binary)
{
    const double base = binary ? 1024.0 : 10.0;
    if (!(value > 0.0)) {
        return base;
    }

    double unit = 1.0;
    while (value >= unit * base) {
        unit *= base;
    }
    while (value < unit && unit > 1.0) {
        unit /= base;
    }

    static const double binarySteps[] = {1, 2, 4, 8, 16, 32, 64, 128, 256, 512, 1024};
    static const double decimalSteps[] = {1, 2, 5, 10};
    const double *steps = binary ? binarySteps : decimalSteps;
    const int count = binary ? 11 : 4;

    const double mantissa = value / unit;
    for (int i = 0; i < count; ++i) {
        if (mantissa <= steps[i]) {
            return steps[i] * unit;
        }
    }
    return base * unit;
}

// Mission Center's graph geometry (graph-widget/src/render.rs).
constexpr double kCornerRadius = 7.0;
constexpr int kGridAlpha = 51;
constexpr int kFillAlpha = 100;
constexpr double kIdealColumnWidth = 60.0;
constexpr double kIdealRowHeight = 50.0;

// Rows come in powers of two so the gridlines fall on halves, quarters or
// eighths of the axis, where the auto-scale ladder's values divide exactly.
int rowCount(double height)
{
    const double ideal = qMax(1.0, height / kIdealRowHeight);
    int rows = 2;
    while (rows * 2 <= ideal * 1.5 && rows < 8) {
        rows *= 2;
    }
    return rows;
}

} // namespace

HistoryGraph::HistoryGraph(const QString &title, int historySeconds, QWidget *parent)
    : QWidget(parent)
    , m_title(title)
    , m_historySeconds(historySeconds)
    , m_capacity(Settings::instance().sampleCount(historySeconds))
{
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    connect(&Settings::instance(), &Settings::pollIntervalChanged, this,
            [this] { applySampleCapacity(); });
}

void HistoryGraph::applySampleCapacity()
{
    m_capacity = Settings::instance().sampleCount(m_historySeconds);
    // A slower speed shortens the buffer, so drop what no longer fits; a
    // faster one just leaves room that fills on the next few ticks.
    for (Series &s : m_series) {
        if (s.values.size() > m_capacity) {
            s.values.remove(m_capacity, s.values.size() - m_capacity);
        }
    }
    update();
}

void HistoryGraph::setDecorations(Decorations decorations)
{
    m_decorations = decorations;
    updateGeometry();
    update();
}

void HistoryGraph::setColor(const QColor &color)
{
    m_color = color;
    update();
}

QColor HistoryGraph::baseColor() const
{
    return m_color.isValid() ? m_color : palette().color(QPalette::Highlight);
}

QColor HistoryGraph::seriesColor(const Series &series) const
{
    return series.color.isValid() ? series.color : baseColor();
}

int HistoryGraph::addSeries(const QString &name, const QColor &color)
{
    Series series;
    series.name = name;
    series.color = color;
    m_series.append(series);
    return m_series.size() - 1;
}

void HistoryGraph::setSeriesDashed(int index, bool dashed)
{
    if (index >= 0 && index < m_series.size()) {
        m_series[index].dashed = dashed;
        update();
    }
}

void HistoryGraph::setSeriesColor(int index, const QColor &color)
{
    if (index >= 0 && index < m_series.size()) {
        m_series[index].color = color;
        update();
    }
}

void HistoryGraph::setYMax(double yMax)
{
    m_yMax = qMax(yMax, 0.001);
    update();
}

void HistoryGraph::setYUnit(const QString &unit)
{
    m_yUnit = unit;
    update();
}

void HistoryGraph::setAxisFormat(AxisFormat format)
{
    m_axisFormat = format;
    update();
}

void HistoryGraph::setAutoScale(bool enabled, double floorValue)
{
    m_autoScale = enabled;
    m_autoScaleFloor = qMax(floorValue, 0.001);
    update();
}

double HistoryGraph::effectiveYMax() const
{
    if (!m_autoScale) {
        return m_yMax;
    }
    double peak = 0.0;
    for (const Series &s : m_series) {
        for (double value : s.values) {
            peak = qMax(peak, value);
        }
    }
    return niceCeiling(qMax(peak, m_autoScaleFloor),
                       m_axisFormat == AxisFormat::ByteRate);
}

void HistoryGraph::pushValue(int seriesIndex, double value)
{
    if (seriesIndex < 0 || seriesIndex >= m_series.size()) {
        return;
    }
    if (seriesIndex == 0) {
        ++m_samplesPushed;
    }
    Series &s = m_series[seriesIndex];
    s.values.prepend(value);
    if (s.values.size() > m_capacity) {
        s.values.removeLast();
    }
    update();
}

void HistoryGraph::setFilled(bool filled)
{
    if (m_filled == filled) {
        return;
    }
    m_filled = filled;
    update();
}

void HistoryGraph::clearHistory()
{
    for (Series &series : m_series) {
        series.values.clear();
    }
    update();
}

QSize HistoryGraph::sizeHint() const
{
    return {480, 220};
}

QSize HistoryGraph::minimumSizeHint() const
{
    if (m_decorations == NoDecorations) {
        return {120, 60};
    }
    if (m_decorations == Caption) {
        // Captions sit outside the plot, so they add height, but the plot
        // itself still needs enough rows to read a shape from.
        return {160, 140};
    }
    return {200, 160};
}

QString HistoryGraph::valueLabel(double value, double yMax) const
{
    if (m_axisFormat == AxisFormat::ByteRate) {
        static const char *units[] = {"B/s", "KiB/s", "MiB/s", "GiB/s", "TiB/s"};
        // The unit comes from the axis maximum, not from each label's own
        // value, so the gridlines read as one scale instead of drifting from
        // B/s at the bottom to MiB/s at the top.
        int unit = 0;
        double divisor = 1.0;
        while (yMax / divisor >= 1024.0 && unit < 4) {
            divisor *= 1024.0;
            ++unit;
        }
        // Step back down a unit when the maximum is only a small multiple of
        // it. Gridlines fall on quarters of the range, so a 1 MiB/s axis in
        // MiB/s reads 0.0 / 0.3 / 0.5 / 0.8 / 1.0 — two of those five labels
        // rounded. The same axis in KiB/s reads 0 / 256 / 512 / 768 / 1024,
        // every one of them exact, because the auto-scale ladder only ever
        // picks powers of two.
        if (unit > 0 && yMax / divisor < 4.0) {
            divisor /= 1024.0;
            --unit;
        }
        const int decimals = (yMax / divisor) < 10.0 ? 1 : 0;
        return QStringLiteral("%1 %2")
            .arg(value / divisor, 0, 'f', decimals)
            .arg(QLatin1String(units[unit]));
    }

    // Decimals track the axis range: gridlines fall on eighths of it, so a
    // range under 1 lands on steps like 0.125 that one decimal renders as a
    // misleading 0.1 / 0.3 / 0.4 sequence.
    int decimals = 1;
    if (yMax >= 10.0) {
        decimals = 0;
    } else if (yMax < 1.0) {
        decimals = 2;
    }
    const QString number = QString::number(value, 'f', decimals);
    return m_yUnit.isEmpty() ? number
                             : QStringLiteral("%1 %2").arg(number, m_yUnit);
}

void HistoryGraph::paintLegend(QPainter &painter, const QRect &row) const
{
    // Whatever font the caller set: the body font above the plot, the
    // caption font when it shares the bottom caption row.
    const QFontMetrics metrics(painter.font());
    QColor dimColor = palette().color(QPalette::WindowText);
    dimColor.setAlpha(160);

    int x = row.right() - 4;
    for (int i = m_series.size() - 1; i >= 0; --i) {
        const Series &s = m_series.at(i);
        const QColor color = seriesColor(s);
        const int nameWidth = metrics.horizontalAdvance(s.name);
        const int swatch = 10;
        x -= nameWidth;
        painter.setPen(dimColor);
        painter.drawText(QRect(x, row.top(), nameWidth, row.height()),
                         Qt::AlignLeft | Qt::AlignVCenter, s.name);
        x -= swatch + 4;
        const QRectF box(x, row.top() + (row.height() - swatch) / 2.0, swatch, swatch);
        if (s.dashed) {
            // Matches the line it stands for: an outline, no fill.
            painter.setPen(QPen(color, 1, Qt::DashLine));
            painter.setBrush(Qt::NoBrush);
            painter.drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
        } else {
            painter.setPen(Qt::NoPen);
            painter.setBrush(color);
            painter.drawRoundedRect(box, 2, 2);
        }
        x -= 14; // gap before the previous entry
    }
}

int HistoryGraph::flowLegend(QPainter *painter, const QFontMetrics &metrics,
                             const QPointF &origin, double width, int rowHeight) const
{
    constexpr int swatch = 10;
    constexpr int gap = 14;
    QColor dimColor = palette().color(QPalette::WindowText);
    dimColor.setAlpha(160);

    int rows = 1;
    double x = 0.0;
    for (const Series &s : m_series) {
        const double entry = swatch + 4 + metrics.horizontalAdvance(s.name);
        if (x > 0.0 && x + entry > width) {
            ++rows;
            x = 0.0;
        }
        if (painter) {
            const double top = origin.y() + (rows - 1) * rowHeight;
            const QRectF box(origin.x() + x, top + (rowHeight - swatch) / 2.0, swatch, swatch);
            const QColor color = seriesColor(s);
            if (s.dashed) {
                painter->setPen(QPen(color, 1, Qt::DashLine));
                painter->setBrush(Qt::NoBrush);
                painter->drawRoundedRect(box.adjusted(0.5, 0.5, -0.5, -0.5), 2, 2);
            } else {
                painter->setPen(Qt::NoPen);
                painter->setBrush(color);
                painter->drawRoundedRect(box, 2, 2);
            }
            painter->setPen(dimColor);
            painter->drawText(QRectF(box.right() + 4, top, width, rowHeight),
                              Qt::AlignLeft | Qt::AlignVCenter, s.name);
        }
        x += entry + gap;
    }
    return rows;
}

void HistoryGraph::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QPalette pal = palette();
    QColor dimColor = pal.color(QPalette::WindowText);
    dimColor.setAlpha(160);
    const QColor base = baseColor();
    QColor gridColor = base;
    gridColor.setAlpha(kGridAlpha);

    // With auto-scaling this is derived from the data, so it is computed once
    // per repaint and threaded through the label and plotting maths below.
    const double yMax = effectiveYMax();

    const bool showTitle = m_decorations.testFlag(Title) && !m_title.isEmpty();
    const bool showLegend = m_decorations.testFlag(Legend) && !m_series.isEmpty();
    const bool showAxes = m_decorations.testFlag(Axes);
    const bool showCaption = m_decorations.testFlag(Caption);

    QFont titleFont = font();
    titleFont.setBold(true);
    const QFontMetrics titleMetrics(titleFont);
    const QFontMetrics axisMetrics(font());

    const QFont captionFont = theming::captionFont(font());
    const QFontMetrics captionMetrics(captionFont);
    const int captionHeight = captionMetrics.height() + 4;

    // With captions the legend moves below the frame, beside the window
    // length, so the top row stays title-and-maximum as in Mission Center.
    const bool legendOnTop = showLegend && !showCaption;
    int titleHeight = (showTitle || legendOnTop) ? titleMetrics.height() + 8 : 0;
    int bottomHeight = 0;
    // A legend that fits shares the bottom row with the window length, on
    // the right; a longer one (Sensors' one series per chip) flows onto rows
    // of its own underneath.
    bool legendInline = false;
    int legendRows = 0;
    if (showCaption) {
        titleHeight = qMax(titleHeight, captionHeight);
        bottomHeight = captionHeight;
        if (showLegend) {
            const double available = width() - 1.0;
            const double windowWidth =
                captionMetrics.horizontalAdvance(tr("%1 seconds").arg(m_historySeconds)) + 24;
            legendInline =
                flowLegend(nullptr, captionMetrics, {}, available - windowWidth, 0) == 1;
            if (!legendInline) {
                legendRows = flowLegend(nullptr, captionMetrics, {}, available, 0);
                bottomHeight += legendRows * captionHeight;
            }
        }
    }
    const int yLabelWidth =
        showAxes ? axisMetrics.horizontalAdvance(valueLabel(yMax, yMax)) + 10 : 0;
    const int xLabelHeight = qMax(showAxes ? axisMetrics.height() + 4 : 0, bottomHeight);

    // Half-pixel inset so the 1px frame lands on whole device pixels.
    const QRectF plot = QRectF(rect()).adjusted(yLabelWidth + 0.5, titleHeight + 0.5,
                                                -0.5, -xLabelHeight - 0.5);
    if (plot.width() < 4 || plot.height() < 4) {
        return;
    }

    if (showTitle) {
        painter.setFont(titleFont);
        painter.setPen(pal.color(QPalette::WindowText));
        painter.drawText(QRectF(0, 2, width() / 2.0, titleMetrics.height()),
                         Qt::AlignLeft | Qt::AlignVCenter, m_title);
    }
    if (legendOnTop) {
        painter.setFont(font());
        paintLegend(painter, QRect(0, 2, width(), titleMetrics.height()));
    }
    if (showCaption) {
        painter.setFont(captionFont);
        painter.setPen(dimColor);
        const QRectF top(plot.left(), 0, plot.width(), captionMetrics.height());
        if (!showTitle) {
            painter.drawText(top, Qt::AlignLeft | Qt::AlignVCenter, m_title);
        }
        painter.drawText(top, Qt::AlignRight | Qt::AlignVCenter, valueLabel(yMax, yMax));
        const QRectF bottom(plot.left(), plot.bottom() + 4, plot.width(),
                            captionMetrics.height());
        painter.drawText(bottom, Qt::AlignLeft | Qt::AlignVCenter,
                         tr("%1 seconds").arg(m_historySeconds));
        if (showLegend && legendInline) {
            paintLegend(painter, bottom.toRect());
        } else {
            painter.drawText(bottom, Qt::AlignRight | Qt::AlignVCenter,
                             valueLabel(0.0, yMax));
            if (showLegend) {
                flowLegend(&painter, captionMetrics,
                           QPointF(plot.left(), bottom.top() + captionHeight),
                           plot.width(), captionHeight);
            }
        }
    }

    const int rows = rowCount(plot.height());
    if (showAxes) {
        painter.setFont(font());
        painter.setPen(dimColor);
        for (int i = 0; i <= rows; ++i) {
            const double fraction = double(i) / rows;
            const double y = plot.bottom() - fraction * plot.height();
            painter.drawText(QRectF(0, y - axisMetrics.height() / 2.0, yLabelWidth - 6,
                                    axisMetrics.height()),
                             Qt::AlignRight | Qt::AlignVCenter,
                             valueLabel(yMax * fraction, yMax));
        }
        painter.drawText(QRectF(plot.left(), plot.bottom() + 3, 120, axisMetrics.height()),
                         Qt::AlignLeft | Qt::AlignTop,
                         tr("%1s ago").arg(m_historySeconds));
        painter.drawText(QRectF(plot.right() - 120, plot.bottom() + 3, 120,
                                axisMetrics.height()),
                         Qt::AlignRight | Qt::AlignTop, tr("now"));
    }

    QPainterPath frame;
    frame.addRoundedRect(plot, kCornerRadius, kCornerRadius);
    painter.save();
    painter.setClipPath(frame);

    // Grid. Horizontal lines are fixed; vertical ones are spaced about 60px
    // apart and advance with every sample, so the grid travels with the data
    // the way a strip chart's paper does.
    const double stepX = plot.width() / qMax(1, m_capacity - 1);
    painter.setPen(QPen(gridColor, 1));
    for (int i = 1; i < rows; ++i) {
        const double y = plot.top() + plot.height() * i / rows;
        painter.drawLine(QPointF(plot.left(), y), QPointF(plot.right(), y));
    }
    const int columns = qMax(1, qRound(plot.width() / kIdealColumnWidth));
    const double columnWidth = plot.width() / columns;
    const double phase = std::fmod(double(m_samplesPushed) * stepX, columnWidth);
    for (double x = plot.right() - phase; x > plot.left(); x -= columnWidth) {
        painter.drawLine(QPointF(x, plot.top()), QPointF(x, plot.bottom()));
    }

    // Series, newest point at the right edge. Drawn back to front so the
    // first (primary) series ends up on top.
    for (int index = m_series.size() - 1; index >= 0; --index) {
        const Series &s = m_series.at(index);
        if (s.values.size() < 2) {
            continue;
        }
        const QColor color = seriesColor(s);

        QPainterPath line;
        for (int i = 0; i < s.values.size(); ++i) {
            const double clamped = qBound(0.0, s.values.at(i), yMax);
            const double x = plot.right() - i * stepX;
            const double y = plot.bottom() - (clamped / yMax) * plot.height();
            if (i == 0) {
                line.moveTo(x, y);
            } else {
                line.lineTo(x, y);
            }
        }

        if (m_filled && !s.dashed) {
            QPainterPath fill = line;
            fill.lineTo(plot.right() - (s.values.size() - 1) * stepX, plot.bottom() + 1);
            fill.lineTo(plot.right(), plot.bottom() + 1);
            fill.closeSubpath();
            QColor fillColor = color;
            fillColor.setAlpha(kFillAlpha);
            painter.fillPath(fill, fillColor);
        }

        QPen pen(color, 1.0);
        if (s.dashed) {
            pen.setDashPattern({5.0, 5.0});
        }
        painter.setPen(pen);
        painter.setBrush(Qt::NoBrush);
        painter.drawPath(line);
    }
    painter.restore();

    painter.setPen(QPen(base, 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawPath(frame);
}
