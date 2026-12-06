#pragma once

#include <QAbstractButton>
#include <QColor>

class MiniGraph;

// One entry in the Performance view's device list, after Mission Center's
// sidebar: an 80×50 thumbnail graph, then a heading and two caption lines
// of live values. A checkable button, so a QButtonGroup gives it exclusive
// selection and it takes keyboard focus like any other control; drawn by
// hand with the same pill as the header's switcher.
class SummaryRow : public QAbstractButton
{
    Q_OBJECT

public:
    SummaryRow(const QString &heading, int historySeconds, QWidget *parent = nullptr);

    void setHeading(const QString &heading);
    // Both lines are elided to the row's width, with the full text kept in
    // the tooltip, so a long model name never widens the sidebar.
    void setLines(const QString &first, const QString &second);
    void setFirstLine(const QString &text) { setLines(text, m_second); }
    void setSecondLine(const QString &text) { setLines(m_first, text); }

    void pushValue(double value);
    // Throughput rows plot against their own rolling peak; see
    // MiniGraph::setAutoScale.
    void setAutoScale(bool enabled);
    void setGraphColor(const QColor &color);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void updateToolTip();

    MiniGraph *m_graph;
    QString m_heading;
    QString m_first;
    QString m_second;
    bool m_keyboardFocus = false;
};
