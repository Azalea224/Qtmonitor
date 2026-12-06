#pragma once

#include <QColor>
#include <QString>
#include <QVector>
#include <QWidget>

class QPainter;

// Custom-painted rolling history chart in Mission Center's style: the plot
// sits in a rounded 1px frame drawn in the graph's colour, over a faint grid
// of the same colour that scrolls left with the data, and each series is a
// thin line over a translucent fill. A secondary series can be dashed so two
// series can share the one resource colour.
//
// Title, legend and axis labels are optional decorations, off by default:
// the Mission Center layout puts those in labels around the graph instead.
class HistoryGraph : public QWidget
{
    Q_OBJECT

public:
    explicit HistoryGraph(const QString &title, int historySeconds,
                          QWidget *parent = nullptr);

    enum Decoration {
        NoDecorations = 0,
        Title = 0x1,
        Legend = 0x2,
        Axes = 0x4, // value labels at the gridlines, "60s ago" / "now"
        // Mission Center's captions: the title and the axis maximum above
        // the frame, the window length and the floor below it. The maximum
        // follows auto-scaling, so it is drawn here rather than by a label
        // the page would have to keep in step.
        Caption = 0x8,
        AllDecorations = Title | Legend | Axes,
    };
    Q_DECLARE_FLAGS(Decorations, Decoration)
    void setDecorations(Decorations decorations);

    // The graph's colour: frame, grid, and any series added without a colour
    // of its own. Invalid (the default) means the palette's Highlight.
    void setColor(const QColor &color);

    // Adds a series, returns its index for pushValue(). An invalid colour
    // follows the graph's colour.
    int addSeries(const QString &name, const QColor &color = QColor());
    void setSeriesColor(int index, const QColor &color);
    // Dashed (5, 5) and unfilled, for a secondary series drawn in the same
    // colour as the first: write beside read, send beside receive.
    void setSeriesDashed(int index, bool dashed);

    // How the Y-axis labels are rendered.
    enum class AxisFormat {
        Number,   // the value plus whatever setYUnit() was given
        ByteRate, // values are bytes per second; the axis picks its own
                  // binary unit from the current range and labels every
                  // gridline in it
    };

    // Y axis runs 0..yMax; values above are clipped when drawing.
    void setYMax(double yMax);
    void setYUnit(const QString &unit); // e.g. "GiB", "%" — appended to labels
    void setAxisFormat(AxisFormat format);

    // Rescales the axis on every repaint to the largest value currently in
    // the window, rounded up to a readable step and never below `floorValue`.
    //
    // Throughput has no natural maximum the way a percentage does: pinning a
    // network chart to the link speed leaves ordinary traffic an invisible
    // sliver against a 2.5 Gb/s axis. Because the labelled axis moves with
    // the data, the reader still sees absolute numbers — unlike a sparkline,
    // nothing is hidden by the rescale.
    void setAutoScale(bool enabled, double floorValue = 1.0);

    void pushValue(int seriesIndex, double value);

    // Whether the area under each line is filled. On by default, which is
    // right for the one- and two-series charts this widget was built for.
    //
    // Turn it off once a chart carries several series. Every series starts
    // from the same zero, so their translucent fills stack: with six
    // temperature lines the overlap compounds into an opaque block that
    // swallows the bottom two thirds of the plot, and a fill that is drawn
    // for all six conveys nothing none of them already showed.
    void setFilled(bool filled);

    // Drops every retained sample, keeping the series themselves.
    //
    // Needed because the buffer holds raw numbers with no unit attached, so a
    // chart whose unit changes underneath it — temperatures when the °C/°F
    // setting is switched — would otherwise draw the old samples as if they
    // had always been in the new unit. Restarting the window is the honest
    // answer: it costs one 60-second history on a setting nobody changes
    // twice, and the alternative is a graph that lies for a minute.
    void clearHistory();

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    struct Series {
        QString name;
        QColor color;
        QVector<double> values; // newest first
        bool dashed = false;
    };

    QColor baseColor() const;
    QColor seriesColor(const Series &series) const;
    void paintLegend(QPainter &painter, const QRect &row) const;
    // The caption-row legend, flowed left to right over as many rows of
    // `rowHeight` as `width` needs. Returns the row count; paints only when
    // `painter` is given.
    int flowLegend(QPainter *painter, const QFontMetrics &metrics, const QPointF &origin,
                   double width, int rowHeight) const;

    // Both take the axis maximum explicitly, because with auto-scaling it is
    // computed per repaint rather than stored.
    QString valueLabel(double value, double yMax) const;
    double effectiveYMax() const;

    void applySampleCapacity();

    const QString m_title;
    // The window is wall-clock seconds; how many samples that is depends on
    // the configured update speed, so it is recomputed when that changes.
    const int m_historySeconds;
    int m_capacity;
    double m_yMax = 1.0;
    QString m_yUnit;
    AxisFormat m_axisFormat = AxisFormat::Number;
    bool m_autoScale = false;
    bool m_filled = true;
    Decorations m_decorations = NoDecorations;
    QColor m_color;
    // Samples pushed to the first series over the graph's lifetime; the grid
    // phase is derived from it so the vertical lines move with the data.
    quint64 m_samplesPushed = 0;
    double m_autoScaleFloor = 1.0;
    QVector<Series> m_series;
};

Q_DECLARE_OPERATORS_FOR_FLAGS(HistoryGraph::Decorations)
