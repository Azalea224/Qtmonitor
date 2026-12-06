#include "resourcepage.h"

#include <QBoxLayout>
#include <QEvent>
#include <QGridLayout>
#include <QLabel>
#include <QScrollArea>

#include "historygraph.h"
#include "theming.h"

namespace {

constexpr int kHistorySeconds = 60;
// Below this page width the two columns stop fitting: a details column of
// about 280px beside graphs that still read as graphs. The default window
// (1100px with the 300px device list) leaves about 800, so it opens with
// both columns.
constexpr int kTwoColumnWidth = 760;
constexpr int kDetailsWidth = 320;
// Graphs stop shrinking here, so a short window scrolls instead of
// flattening them into slivers.
constexpr int kGraphMinimumHeight = 170;

} // namespace

ResourcePage::ResourcePage(const QString &title, const QColor &color, QWidget *parent)
    : QWidget(parent)
    , m_color(color)
    , m_content(new QWidget)
{
    m_title = new QLabel(title, m_content);
    m_title->setFont(theming::title1Font(font()));

    m_device = new QLabel(m_content);
    m_device->setFont(theming::title3Font(font()));
    m_device->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    // The name is elided to fit rather than allowed to widen the page.
    m_device->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_device->setMinimumWidth(40);
    // Re-elided when the label itself is resized, which happens after the
    // page's own resize event, once the layout has run.
    m_device->installEventFilter(this);

    auto *header = new QHBoxLayout;
    header->setSpacing(24);
    header->addWidget(m_title, 0, Qt::AlignBottom);
    header->addWidget(m_device, 1, Qt::AlignBottom);

    m_graphs = new QVBoxLayout;
    m_graphs->setSpacing(14);

    m_details = new QWidget(m_content);
    m_detailsLayout = new QVBoxLayout(m_details);
    m_detailsLayout->setContentsMargins(0, 0, 0, 0);
    m_detailsLayout->setSpacing(6);

    m_statsHolder = new QWidget(m_details);
    m_stats = new QGridLayout(m_statsHolder);
    m_stats->setContentsMargins(0, 0, 0, 8);
    m_stats->setHorizontalSpacing(16);
    m_stats->setVerticalSpacing(12);
    m_statsHolder->setVisible(false);
    m_detailsLayout->addWidget(m_statsHolder);

    m_body = new QBoxLayout(QBoxLayout::LeftToRight);
    m_body->setSpacing(24);
    m_body->addLayout(m_graphs, 1);
    // Top-aligned: the details keep their natural height and the graphs
    // take whatever the window has to spare.
    m_body->addWidget(m_details, 0, Qt::AlignTop);

    auto *layout = new QVBoxLayout(m_content);
    layout->setContentsMargins(20, 16, 20, 20);
    layout->setSpacing(16);
    layout->addLayout(header);
    layout->addLayout(m_body, 1);

    auto *scroll = new QScrollArea(this);
    scroll->setWidget(m_content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    // As needed, not off: in a very narrow window an unbreakable value (an
    // IPv6 address, a sensor table) must stay reachable.
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);

    auto *pageLayout = new QVBoxLayout(this);
    pageLayout->setContentsMargins(0, 0, 0, 0);
    pageLayout->addWidget(scroll);

    updateLayoutMode();
}

void ResourcePage::setTitle(const QString &title)
{
    m_title->setText(title);
}

void ResourcePage::setDeviceName(const QString &name)
{
    m_deviceText = name;
    m_device->setToolTip(name);
    updateDeviceElision();
}

void ResourcePage::updateDeviceElision()
{
    const int width = m_device->width();
    m_device->setText(width > 0
                          ? m_device->fontMetrics().elidedText(m_deviceText,
                                                               Qt::ElideRight, width)
                          : m_deviceText);
}

HistoryGraph *ResourcePage::addGraph(const QString &caption, int stretch)
{
    auto *graph = new HistoryGraph(caption, kHistorySeconds, m_content);
    graph->setDecorations(HistoryGraph::Caption);
    graph->setColor(m_color);
    graph->setMinimumHeight(kGraphMinimumHeight);
    m_graphs->addWidget(graph, stretch);
    return graph;
}

void ResourcePage::addGraphWidget(QWidget *widget, int stretch)
{
    widget->setParent(m_content);
    m_graphs->addWidget(widget, stretch);
}

QLabel *ResourcePage::addGraphHint(const QString &text)
{
    auto *hint = new QLabel(text, m_content);
    hint->setWordWrap(true);
    hint->setTextInteractionFlags(Qt::TextSelectableByMouse);
    markSecondary(hint);
    m_graphs->addWidget(hint, 0, Qt::AlignTop);
    return hint;
}

QLabel *ResourcePage::addStat(const QString &caption, const QString &value)
{
    auto *block = new QWidget(m_statsHolder);
    auto *layout = new QVBoxLayout(block);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    auto *captionLabel = new QLabel(caption, block);
    captionLabel->setFont(theming::captionFont(font()));
    markSecondary(captionLabel);
    auto *valueLabel = new QLabel(value, block);
    valueLabel->setFont(theming::title3Font(font()));
    valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(captionLabel);
    layout->addWidget(valueLabel);

    m_stats->addWidget(block, m_statCount / 2, m_statCount % 2, Qt::AlignLeft | Qt::AlignTop);
    m_stats->setColumnStretch(0, 1);
    m_stats->setColumnStretch(1, 1);
    ++m_statCount;
    m_statsHolder->setVisible(true);
    return valueLabel;
}

QLabel *ResourcePage::addDetail(const QString &key, const QString &value, bool stacked)
{
    if (value.isEmpty()) {
        return nullptr;
    }
    if (stacked) {
        auto *row = new QWidget(m_details);
        auto *layout = new QVBoxLayout(row);
        layout->setContentsMargins(0, 0, 0, 0);
        layout->setSpacing(0);
        auto *keyLabel = markSecondary(new QLabel(key, row));
        auto *valueLabel = new QLabel(value, row);
        valueLabel->setWordWrap(true);
        valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
        layout->addWidget(keyLabel);
        layout->addWidget(valueLabel);
        m_detailsLayout->addWidget(row);
        return valueLabel;
    }
    // A box layout per row rather than one grid for the whole list: a box
    // layout honours a wrapped label's height-for-width, which is what lets
    // a long value (an IPv6 list, an instruction-set list) wrap inside the
    // column instead of widening it or being clipped to one line.
    auto *row = new QWidget(m_details);
    auto *layout = new QHBoxLayout(row);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(12);

    auto *keyLabel = new QLabel(key, row);
    markSecondary(keyLabel);
    keyLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    auto *valueLabel = new QLabel(value, row);
    valueLabel->setWordWrap(true);
    valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
    valueLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    layout->addWidget(keyLabel, 0, Qt::AlignTop);
    layout->addWidget(valueLabel, 1);

    m_detailKeys.append(keyLabel);
    m_detailsLayout->addWidget(row);
    alignDetailKeys();
    return valueLabel;
}

void ResourcePage::alignDetailKeys()
{
    // Every key column the same width, so the values line up as if this were
    // one grid.
    int widest = 0;
    for (QLabel *key : std::as_const(m_detailKeys)) {
        widest = qMax(widest, key->sizeHint().width());
    }
    for (QLabel *key : std::as_const(m_detailKeys)) {
        key->setFixedWidth(widest);
    }
}

QLabel *ResourcePage::addDetailHeading(const QString &title)
{
    auto *heading = new QLabel(title, m_details);
    heading->setFont(theming::headingFont(font()));
    // The gap above is the label's own margin, not a spacer item, so a
    // heading hidden until there is something under it leaves no gap.
    if (m_detailsLayout->count() > 1) {
        heading->setContentsMargins(0, 10, 0, 0);
    }
    m_detailsLayout->addWidget(heading);
    return heading;
}

void ResourcePage::addDetailWidget(QWidget *widget)
{
    widget->setParent(m_details);
    m_detailsLayout->addWidget(widget);
}

void ResourcePage::setDetailsBelow(bool below)
{
    m_detailsBelow = below;
    updateLayoutMode();
}

QLabel *ResourcePage::markSecondary(QLabel *label)
{
    m_secondary.append(label);
    theming::markSecondary(label, palette());
    return label;
}

void ResourcePage::forgetSecondary(QLabel *label)
{
    m_secondary.removeAll(label);
}

void ResourcePage::applyTheme()
{
    for (QLabel *label : std::as_const(m_secondary)) {
        theming::markSecondary(label, palette());
    }
}

void ResourcePage::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange
        || event->type() == QEvent::ApplicationPaletteChange) {
        applyTheme();
    } else if (event->type() == QEvent::FontChange) {
        alignDetailKeys();
    }
    QWidget::changeEvent(event);
}

void ResourcePage::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateLayoutMode();
}

bool ResourcePage::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_device && event->type() == QEvent::Resize) {
        updateDeviceElision();
    }
    return QWidget::eventFilter(watched, event);
}

void ResourcePage::updateLayoutMode()
{
    const bool stacked = m_detailsBelow || width() < kTwoColumnWidth;
    if (m_layoutApplied && stacked == m_stacked) {
        return; // only re-lay out when the mode actually flips
    }
    m_layoutApplied = true;
    m_stacked = stacked;
    if (stacked) {
        m_body->setDirection(QBoxLayout::TopToBottom);
        m_details->setMinimumWidth(0);
        m_details->setMaximumWidth(QWIDGETSIZE_MAX);
    } else {
        m_body->setDirection(QBoxLayout::LeftToRight);
        m_details->setFixedWidth(kDetailsWidth);
    }
}
