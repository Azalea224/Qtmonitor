#pragma once

#include <QColor>
#include <QVector>
#include <QWidget>

class QBoxLayout;
class QGridLayout;
class QLabel;
class QVBoxLayout;
class HistoryGraph;

// The layout every Performance page shares, after Mission Center's: a large
// title with the device name opposite, graphs filling the left, and a
// details column on the right that opens with big values under small
// captions, then label/value pairs. When the page is too narrow for two
// columns the details move under the graphs.
//
// Subclasses build their content in the constructor through the add*()
// calls, which create the widgets in the right place and track the labels
// that need the secondary tint, so the pages stay about their data.
class ResourcePage : public QWidget
{
    Q_OBJECT

public:
    ResourcePage(const QString &title, const QColor &color, QWidget *parent = nullptr);

protected:
    void setTitle(const QString &title);
    void setDeviceName(const QString &name);

    // A graph in the page's colour with Mission Center's captions: `caption`
    // and the axis maximum above it, the window length and zero below.
    HistoryGraph *addGraph(const QString &caption, int stretch = 1);
    // Anything else in the graph column: the per-core grid, the memory
    // composition bar, a hint where there is nothing to plot.
    void addGraphWidget(QWidget *widget, int stretch = 0);
    // A wrapped, selectable secondary-text paragraph in the graph column.
    QLabel *addGraphHint(const QString &text);

    // A big value under a small caption, two to a row at the top of the
    // details column. Returns the value label.
    QLabel *addStat(const QString &caption, const QString &value = QStringLiteral("—"));
    // A label/value row. An empty value means "not known" for static
    // details, so the row is skipped and nullptr returned; live rows start
    // at an em dash and are filled by the sample handlers.
    // `stacked` puts the value under the key at the column's full width, for
    // values that are long and unbreakable (IPv6 addresses).
    QLabel *addDetail(const QString &key, const QString &value, bool stacked = false);
    // A small bold heading starting a group of detail rows.
    QLabel *addDetailHeading(const QString &title);
    // A custom block in the details column (the Filesystems list).
    void addDetailWidget(QWidget *widget);

    // Always put the details under the graphs, for a page whose details are
    // wider than a side column (Sensors' per-chip tables).
    void setDetailsBelow(bool below);

    // Applies the secondary tint now and again on every palette change.
    QLabel *markSecondary(QLabel *label);
    void forgetSecondary(QLabel *label);

    QColor color() const { return m_color; }
    // Parent for widgets a subclass builds itself.
    QWidget *content() const { return m_content; }

    void changeEvent(QEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void applyTheme();
    void updateLayoutMode();
    void updateDeviceElision();
    void alignDetailKeys();

    QColor m_color;
    QWidget *m_content;
    QLabel *m_title;
    QLabel *m_device;
    QString m_deviceText;
    QBoxLayout *m_body;
    QVBoxLayout *m_graphs;
    QWidget *m_details;
    QVBoxLayout *m_detailsLayout;
    QGridLayout *m_stats;
    QWidget *m_statsHolder;
    int m_statCount = 0;
    QVector<QLabel *> m_detailKeys;
    QVector<QLabel *> m_secondary;
    bool m_detailsBelow = false;
    bool m_stacked = false;
    bool m_layoutApplied = false;
};
