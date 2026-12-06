#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

// Lightweight history graph for dense places: the Performance sidebar
// thumbnails and the per-core grid. Same look as HistoryGraph — a rounded
// frame, a translucent fill under a thin line, optionally a faint grid —
// with no labels at all.
class MiniGraph : public QWidget
{
    Q_OBJECT

public:
    explicit MiniGraph(int historySeconds, QWidget *parent = nullptr);

    // Values are percentages, 0..100, unless auto-scaling is on.
    void pushValue(double percent);

    // Plots against the largest value currently in the window instead of a
    // fixed 0..100. For throughput there is no meaningful percentage to plot:
    // a 2.5 Gb/s link at ordinary use would be a flat line on the floor. The
    // row's numbers live next to it, so the sparkline only has to carry the
    // shape.
    void setAutoScale(bool enabled);

    // Invalid (the default) follows the palette's Highlight.
    void setColor(const QColor &color);

    // A faint grid behind the data. Mission Center draws one on the per-core
    // cells and none on the sidebar thumbnails, where it would be noise.
    void setGridVisible(bool visible);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void applySampleCapacity();

    // As in HistoryGraph: a wall-clock window, converted to a sample count at
    // whatever update speed is configured.
    const int m_historySeconds;
    int m_capacity;
    bool m_autoScale = false;
    bool m_gridVisible = false;
    QColor m_color;
    quint64 m_samplesPushed = 0; // grid phase, as in HistoryGraph
    QVector<double> m_values; // newest first
};
