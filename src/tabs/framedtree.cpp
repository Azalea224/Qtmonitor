#include "framedtree.h"

#include <QEvent>
#include <QFileInfo>
#include <QPainter>
#include <QPainterPath>
#include <QVBoxLayout>

#include "theming.h"

namespace {

constexpr int kHeaderPaddingX = 8;
constexpr int kHeaderPaddingY = 6;
constexpr int kChevronWidth = 8;
constexpr int kRowPadding = 14;
constexpr int kIconSize = 20;
constexpr double kFrameRadius = 12.0;

QColor ruleColor(const QPalette &palette)
{
    QColor rule = palette.color(QPalette::WindowText);
    rule.setAlpha(36);
    return rule;
}

QColor blend(const QColor &under, const QColor &over, double alpha)
{
    return QColor::fromRgbF(under.redF() + (over.redF() - under.redF()) * alpha,
                            under.greenF() + (over.greenF() - under.greenF()) * alpha,
                            under.blueF() + (over.blueF() - under.blueF()) * alpha);
}

} // namespace

QIcon resolveIcon(const QString &name, const QIcon &fallback)
{
    QIcon icon;
    if (QFileInfo(name).isAbsolute()) {
        if (QFileInfo::exists(name)) {
            icon = QIcon(name);
        }
    } else if (!name.isEmpty()) {
        icon = QIcon::fromTheme(name);
    }
    return icon.isNull() ? fallback : icon;
}

// ------------------------------------------------------------- TotalsHeader

TotalsHeader::TotalsHeader(int totalRole, QWidget *parent)
    : QHeaderView(Qt::Horizontal, parent)
    , m_totalRole(totalRole)
{
    setHighlightSections(false);
    setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
}

QSize TotalsHeader::sizeHint() const
{
    QSize size = QHeaderView::sizeHint();
    const QFontMetrics title(font());
    int height = title.height() + kHeaderPaddingY * 2;
    if (m_totalRole >= 0) {
        height += QFontMetrics(theming::headingFont(font())).height();
    }
    size.setHeight(height);
    return size;
}

QSize TotalsHeader::sectionSizeFromContents(int logicalIndex) const
{
    if (!model()) {
        return QHeaderView::sectionSizeFromContents(logicalIndex);
    }
    const QString title = model()->headerData(logicalIndex, orientation()).toString();
    int width = QFontMetrics(font()).horizontalAdvance(title) + kChevronWidth + 6;
    if (m_totalRole >= 0) {
        const QString total =
            model()->headerData(logicalIndex, orientation(), m_totalRole).toString();
        width = qMax(width,
                     QFontMetrics(theming::headingFont(font())).horizontalAdvance(total));
    }
    return {width + kHeaderPaddingX * 2, sizeHint().height()};
}

void TotalsHeader::paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const
{
    if (!rect.isValid() || !model()) {
        return;
    }
    painter->save();
    painter->setRenderHint(QPainter::Antialiasing);

    const QAbstractItemModel *source = model();
    const QString title = source->headerData(logicalIndex, orientation()).toString();
    const QString total = m_totalRole >= 0
        ? source->headerData(logicalIndex, orientation(), m_totalRole).toString()
        : QString();
    const QVariant alignment =
        source->headerData(logicalIndex, orientation(), Qt::TextAlignmentRole);
    const Qt::Alignment horizontal = alignment.isValid()
        ? Qt::Alignment(alignment.toInt()) & Qt::AlignHorizontal_Mask
        : Qt::AlignLeft;
    const bool right = horizontal & Qt::AlignRight;

    const QRect inner = rect.adjusted(kHeaderPaddingX, kHeaderPaddingY, -kHeaderPaddingX,
                                      -kHeaderPaddingY);
    const QFontMetrics titleMetrics(font());
    QRect titleRect(inner.left(), inner.top(), inner.width(), titleMetrics.height());

    // The sort chevron sits on the title line, on the side away from the
    // text's alignment edge so the titles stay lined up with the cells.
    const bool sorted = isSortIndicatorShown() && sortIndicatorSection() == logicalIndex;
    if (sorted) {
        const int titleWidth = qMin(titleMetrics.horizontalAdvance(title),
                                    inner.width() - kChevronWidth - 4);
        const int x = right ? inner.right() - titleWidth - 4 - kChevronWidth
                            : inner.left() + titleWidth + 4;
        const double cy = titleRect.center().y() + 0.5;
        const bool ascending = sortIndicatorOrder() == Qt::AscendingOrder;
        const double dy = ascending ? -2.0 : 2.0;
        QPainterPath chevron;
        chevron.moveTo(x, cy - dy);
        chevron.lineTo(x + kChevronWidth / 2.0, cy + dy);
        chevron.lineTo(x + kChevronWidth, cy - dy);
        painter->setPen(QPen(theming::secondaryTextColor(palette()), 1.5, Qt::SolidLine,
                             Qt::RoundCap, Qt::RoundJoin));
        painter->drawPath(chevron);
        if (right) {
            titleRect.setLeft(x + kChevronWidth + 4);
        } else {
            titleRect.setRight(x - 4);
        }
    }

    painter->setFont(font());
    painter->setPen(theming::secondaryTextColor(palette()));
    painter->drawText(titleRect, horizontal | Qt::AlignVCenter,
                      titleMetrics.elidedText(title, Qt::ElideRight, titleRect.width()));

    if (!total.isEmpty()) {
        const QFont heading = theming::headingFont(font());
        const QFontMetrics headingMetrics(heading);
        const QRect totalRect(inner.left(), titleRect.bottom() + 1, inner.width(),
                              headingMetrics.height());
        painter->setFont(heading);
        painter->setPen(palette().color(QPalette::WindowText));
        painter->drawText(totalRect, horizontal | Qt::AlignVCenter,
                          headingMetrics.elidedText(total, Qt::ElideRight, totalRect.width()));
    }

    painter->fillRect(QRect(rect.left(), rect.bottom(), rect.width(), 1), ruleColor(palette()));
    painter->restore();
}

// ------------------------------------------------------- FramedTreeDelegate

FramedTreeDelegate::FramedTreeDelegate(QObject *parent)
    : QStyledItemDelegate(parent)
{
}

void FramedTreeDelegate::setIconRole(int role, const QIcon &fallback)
{
    m_iconRole = role;
    m_fallbackIcon = fallback;
    m_icons.clear();
}

bool FramedTreeDelegate::isSection(const QModelIndex &index) const
{
    return m_sectionRows && !index.parent().isValid();
}

QIcon FramedTreeDelegate::iconFor(const QString &name) const
{
    const auto cached = m_icons.constFind(name);
    if (cached != m_icons.constEnd()) {
        return *cached;
    }
    const QIcon icon = resolveIcon(name, m_fallbackIcon);
    m_icons.insert(name, icon);
    return icon;
}

void FramedTreeDelegate::initStyleOption(QStyleOptionViewItem *option,
                                         const QModelIndex &index) const
{
    QStyledItemDelegate::initStyleOption(option, index);
    // The selection tint already marks the current row; a dotted focus
    // rectangle on top of it is noise.
    option->state &= ~QStyle::State_HasFocus;

    if (isSection(index)) {
        option->font = theming::headingFont(option->font);
        option->icon = QIcon();
        option->features &= ~QStyleOptionViewItem::HasDecoration;
        return;
    }
    if (m_iconRole >= 0 && index.column() == 0) {
        const QVariant name = index.data(m_iconRole);
        if (name.isValid()) {
            option->icon = iconFor(name.toString());
            option->features |= QStyleOptionViewItem::HasDecoration;
            option->decorationSize = QSize(kIconSize, kIconSize);
        }
    }
}

QSize FramedTreeDelegate::sizeHint(const QStyleOptionViewItem &option,
                                   const QModelIndex &index) const
{
    QSize size = QStyledItemDelegate::sizeHint(option, index);
    const int text = QFontMetrics(theming::headingFont(option.font)).height();
    // Every row the same, roomy height: sections included, so the view can
    // keep uniform row heights.
    size.setHeight(qMax(size.height(), qMax(text, kIconSize) + kRowPadding));
    return size;
}

// ----------------------------------------------------------- FramedTreeView

FramedTreeView::FramedTreeView(QWidget *parent)
    : QTreeView(parent)
{
    connect(this, &QTreeView::collapsed, this, [this](const QModelIndex &index) {
        if (m_sectionRows && !index.parent().isValid()) {
            expand(index);
        }
    });
}

void FramedTreeView::setSectionRows(bool sections)
{
    m_sectionRows = sections;
    if (sections) {
        expandSections();
    }
}

void FramedTreeView::expandSections()
{
    if (!m_sectionRows || !model()) {
        return;
    }
    for (int row = 0; row < model()->rowCount(); ++row) {
        const QModelIndex index = model()->index(row, 0);
        if (!isExpanded(index)) {
            expand(index);
        }
    }
}

void FramedTreeView::collapseGroups()
{
    collapseAll();
    expandSections();
}

void FramedTreeView::setStretchColumn(int column, int minimumWidth)
{
    m_stretchColumn = column;
    m_stretchMinimum = minimumWidth;
    // Interactive, not Stretch: a stretched section has no floor of its own
    // and a restored header state may carry the Stretch mode back in.
    header()->setSectionResizeMode(column, QHeaderView::Interactive);
    header()->setStretchLastSection(false);
    // Dragging another column wider or narrower changes what is left over.
    // Connected here, not in the constructor: FramedTree swaps the header.
    disconnect(m_sectionResized);
    m_sectionResized = connect(header(), &QHeaderView::sectionResized, this, [this](int logical) {
        if (logical != m_stretchColumn) {
            fitStretchColumn();
        }
    });
    fitStretchColumn();
}

void FramedTreeView::fitStretchColumn()
{
    if (m_fitting || m_stretchColumn < 0 || m_stretchColumn >= header()->count()) {
        return;
    }
    int others = 0;
    for (int logical = 0; logical < header()->count(); ++logical) {
        if (logical != m_stretchColumn && !header()->isSectionHidden(logical)) {
            others += header()->sectionSize(logical);
        }
    }
    const int width = qMax(m_stretchMinimum, viewport()->width() - others);
    if (header()->sectionSize(m_stretchColumn) == width) {
        return;
    }
    m_fitting = true;
    header()->resizeSection(m_stretchColumn, width);
    m_fitting = false;
}

void FramedTreeView::updateGeometries()
{
    QTreeView::updateGeometries();
    // Runs on resizes, scroll bars coming and going, and columns being
    // shown or hidden: every case that changes the width left over.
    fitStretchColumn();
}

void FramedTreeView::setModel(QAbstractItemModel *model)
{
    QTreeView::setModel(model);
    if (model) {
        connect(model, &QAbstractItemModel::rowsRemoved, this, [this] {
            if (m_clearCurrent) {
                m_clearCurrent = false;
                selectionModel()->clear();
            }
        });
    }
}

void FramedTreeView::rowsAboutToBeRemoved(const QModelIndex &parent, int start, int end)
{
    // The current row, or a group it sits in, is among those going away.
    for (QModelIndex index = currentIndex(); index.isValid(); index = index.parent()) {
        if (index.parent() == parent && index.row() >= start && index.row() <= end) {
            m_clearCurrent = true;
            break;
        }
    }
    QTreeView::rowsAboutToBeRemoved(parent, start, end);
}

void FramedTreeView::drawBranches(QPainter *painter, const QRect &rect,
                                  const QModelIndex &index) const
{
    if (m_sectionRows && !index.parent().isValid()) {
        return; // a section cannot be collapsed, so it gets no arrow
    }
    QTreeView::drawBranches(painter, rect, index);
}

// --------------------------------------------------------------- FramedTree

FramedTree::FramedTree(int totalRole, QWidget *parent)
    : QWidget(parent)
    , m_view(new FramedTreeView(this))
    , m_header(new TotalsHeader(totalRole, m_view))
    , m_delegate(new FramedTreeDelegate(m_view))
{
    m_view->setHeader(m_header);
    m_view->setItemDelegate(m_delegate);
    m_view->setFrameShape(QFrame::NoFrame);
    m_view->setAlternatingRowColors(false);
    m_view->setUniformRowHeights(true);
    m_view->setMouseTracking(true);
    m_view->setIndentation(18);
    // The card paints the base colour; the view, its viewport and the header
    // stay transparent so its rounded corners show.
    m_view->setAutoFillBackground(false);
    m_view->viewport()->setAutoFillBackground(false);
    m_header->setAutoFillBackground(false);
    m_header->viewport()->setAutoFillBackground(false);

    auto *layout = new QVBoxLayout(this);
    // Insets keep square row and scrollbar corners inside the rounding.
    layout->setContentsMargins(6, 2, 6, 6);
    layout->addWidget(m_view);

    applyPalette();
}

void FramedTree::applyPalette()
{
    // Selection is the same quiet WindowText tint as the pills elsewhere,
    // made opaque over the card so a style that ignores alpha still gets
    // the right colour.
    QPalette viewPalette = palette();
    const QColor base = viewPalette.color(QPalette::Base);
    const QColor tint = blend(base, viewPalette.color(QPalette::WindowText), 0.14);
    for (const auto group : {QPalette::Active, QPalette::Inactive}) {
        viewPalette.setColor(group, QPalette::Highlight, tint);
        viewPalette.setColor(group, QPalette::HighlightedText,
                             viewPalette.color(group, QPalette::Text));
    }
    m_view->setPalette(viewPalette);
    update();
}

void FramedTree::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(ruleColor(palette()), 1));
    painter.setBrush(palette().color(QPalette::Base));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), kFrameRadius,
                            kFrameRadius);
}

void FramedTree::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange) {
        applyPalette();
    }
    QWidget::changeEvent(event);
}
