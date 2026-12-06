#include "summaryrow.h"

#include <QFocusEvent>
#include <QKeyEvent>
#include <QLayout>
#include <QPainter>

#include <algorithm>

#include "minigraph.h"
#include "theming.h"

namespace {

constexpr int kGraphWidth = 80;
constexpr int kGraphHeight = 50;
constexpr int kPadding = 8;
constexpr int kGap = 10;

} // namespace

SummaryRow::SummaryRow(const QString &heading, int historySeconds, QWidget *parent)
    : QAbstractButton(parent)
    , m_graph(new MiniGraph(historySeconds, this))
    , m_heading(heading)
{
    setCheckable(true);
    setFocusPolicy(Qt::TabFocus);
    setAttribute(Qt::WA_Hover);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(heading);

    m_graph->setFixedSize(kGraphWidth, kGraphHeight);
    m_graph->move(kPadding, kPadding);
    // Clicks on the thumbnail belong to the row.
    m_graph->setAttribute(Qt::WA_TransparentForMouseEvents);
    updateToolTip();
}

void SummaryRow::setHeading(const QString &heading)
{
    if (heading == m_heading) {
        return;
    }
    m_heading = heading;
    setAccessibleName(heading);
    updateToolTip();
    update();
}

void SummaryRow::setLines(const QString &first, const QString &second)
{
    if (first == m_first && second == m_second) {
        return;
    }
    m_first = first;
    m_second = second;
    updateToolTip();
    update();
}

void SummaryRow::updateToolTip()
{
    QStringList lines{m_heading};
    for (const QString &line : {m_first, m_second}) {
        if (!line.isEmpty()) {
            lines.append(line);
        }
    }
    setToolTip(lines.join(QLatin1Char('\n')));
}

void SummaryRow::pushValue(double value)
{
    m_graph->pushValue(value);
}

void SummaryRow::setAutoScale(bool enabled)
{
    m_graph->setAutoScale(enabled);
}

void SummaryRow::setGraphColor(const QColor &color)
{
    m_graph->setColor(color);
}

QSize SummaryRow::sizeHint() const
{
    return {240, kGraphHeight + 2 * kPadding};
}

QSize SummaryRow::minimumSizeHint() const
{
    return {kGraphWidth + 2 * kPadding + 60, kGraphHeight + 2 * kPadding};
}

void SummaryRow::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF pill = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    if (isDown()) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Pressed);
    } else if (isChecked()) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Selected);
    } else if (underMouse()) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Hover);
    }
    if (hasFocus() && m_keyboardFocus) {
        painter.setPen(QPen(palette().color(QPalette::Highlight), 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(pill.adjusted(1, 1, -1, -1), theming::kPillRadius,
                                theming::kPillRadius);
    }

    const int textLeft = kPadding + kGraphWidth + kGap;
    const int textWidth = width() - textLeft - kPadding;
    if (textWidth <= 0) {
        return;
    }

    const QFont headingFont = theming::headingFont(font());
    const QFont captionFont = theming::captionFont(font());
    const QFontMetrics headingMetrics(headingFont);
    const QFontMetrics captionMetrics(captionFont);

    // The three lines are centred as a block against the thumbnail.
    const int lineGap = 2;
    const int blockHeight = headingMetrics.height() + 2 * (captionMetrics.height() + lineGap);
    int y = (height() - blockHeight) / 2;

    painter.setFont(headingFont);
    painter.setPen(palette().color(QPalette::WindowText));
    painter.drawText(QRect(textLeft, y, textWidth, headingMetrics.height()),
                     Qt::AlignLeft | Qt::AlignVCenter,
                     headingMetrics.elidedText(m_heading, Qt::ElideRight, textWidth));
    y += headingMetrics.height() + lineGap;

    painter.setFont(captionFont);
    painter.setPen(theming::secondaryTextColor(palette()));
    for (const QString &line : {m_first, m_second}) {
        painter.drawText(QRect(textLeft, y, textWidth, captionMetrics.height()),
                         Qt::AlignLeft | Qt::AlignVCenter,
                         captionMetrics.elidedText(line, Qt::ElideRight, textWidth));
        y += captionMetrics.height() + lineGap;
    }
}

void SummaryRow::keyPressEvent(QKeyEvent *event)
{
    // Up and Down walk the list and select as they go, like a list view;
    // the parent column holds the rows in order.
    if ((event->key() == Qt::Key_Up || event->key() == Qt::Key_Down) && parentWidget()) {
        // Siblings in the order shown. Not creation order: battery rows are
        // inserted above Sensors after it was made.
        QList<SummaryRow *> rows =
            parentWidget()->findChildren<SummaryRow *>(Qt::FindDirectChildrenOnly);
        if (QLayout *layout = parentWidget()->layout()) {
            std::stable_sort(rows.begin(), rows.end(),
                             [layout](SummaryRow *a, SummaryRow *b) {
                                 return layout->indexOf(a) < layout->indexOf(b);
                             });
        }
        const int step = event->key() == Qt::Key_Down ? 1 : -1;
        for (int i = int(rows.indexOf(this)) + step; i >= 0 && i < rows.size(); i += step) {
            SummaryRow *row = rows.at(i);
            if (!row->isHidden()) {
                row->setFocus(Qt::TabFocusReason);
                row->click();
                break;
            }
        }
        return;
    }
    QAbstractButton::keyPressEvent(event);
}

void SummaryRow::focusInEvent(QFocusEvent *event)
{
    m_keyboardFocus = event->reason() == Qt::TabFocusReason
        || event->reason() == Qt::BacktabFocusReason;
    QAbstractButton::focusInEvent(event);
}

void SummaryRow::focusOutEvent(QFocusEvent *event)
{
    m_keyboardFocus = false;
    QAbstractButton::focusOutEvent(event);
}
