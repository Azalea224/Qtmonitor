#include "headerbar.h"

#include <QButtonGroup>
#include <QEvent>
#include <QFocusEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>

#include "glyphicons.h"
#include "tabs/theming.h"

namespace {

constexpr int kIconSize = 16;
constexpr int kPillPaddingX = 12;
constexpr int kPillHeight = 34;

} // namespace

PillButton::PillButton(const QIcon &icon, const QString &text,
                                       QWidget *parent)
    : QAbstractButton(parent)
{
    setIcon(icon);
    setText(text);
    setFocusPolicy(Qt::TabFocus);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
}

void PillButton::setFilled(bool filled)
{
    m_filled = filled;
    update();
}

QSize PillButton::sizeHint() const
{
    if (text().isEmpty()) {
        return {kPillHeight, kPillHeight};
    }
    QFont bold = font();
    bold.setBold(true);
    // Measured in the bold face so the button does not change width when it
    // becomes the checked one.
    const int textWidth = QFontMetrics(bold).horizontalAdvance(text());
    const int iconWidth = icon().isNull() ? 0 : kIconSize + 8;
    return {kPillPaddingX * 2 + iconWidth + textWidth, kPillHeight};
}

void PillButton::enterEvent(QEnterEvent *event)
{
    m_hovered = true;
    update();
    QAbstractButton::enterEvent(event);
}

void PillButton::leaveEvent(QEvent *event)
{
    m_hovered = false;
    update();
    QAbstractButton::leaveEvent(event);
}

void PillButton::focusInEvent(QFocusEvent *event)
{
    m_keyboardFocus = event->reason() == Qt::TabFocusReason
        || event->reason() == Qt::BacktabFocusReason;
    QAbstractButton::focusInEvent(event);
}

void PillButton::focusOutEvent(QFocusEvent *event)
{
    m_keyboardFocus = false;
    QAbstractButton::focusOutEvent(event);
}

void PillButton::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const QRectF pill = QRectF(rect()).adjusted(1, 2, -1, -2);
    const bool enabled = isEnabled();
    // A filled button sits one step up the tint scale, so it reads as a
    // button at rest and still answers hover and press.
    if (enabled && isDown()) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Pressed);
    } else if (isChecked() || (m_filled && enabled && m_hovered)) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Selected);
    } else if (m_hovered || m_filled) {
        theming::paintPill(painter, pill, palette(), theming::PillState::Hover);
    }
    if (hasFocus() && m_keyboardFocus) {
        QColor ring = palette().color(QPalette::Highlight);
        painter.setPen(QPen(ring, 2));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(pill.adjusted(1, 1, -1, -1), theming::kPillRadius,
                                theming::kPillRadius);
    }

    if (text().isEmpty()) {
        icon().paint(&painter, QRect((width() - kIconSize) / 2, (height() - kIconSize) / 2,
                                     kIconSize, kIconSize));
        return;
    }

    QFont labelFont = font();
    labelFont.setBold(isChecked());
    const QFontMetrics metrics(labelFont);
    const int iconWidth = icon().isNull() ? 0 : kIconSize + 8;
    const int contentWidth = iconWidth + metrics.horizontalAdvance(text());
    const int x = (width() - contentWidth) / 2;

    if (iconWidth > 0) {
        icon().paint(&painter, QRect(x, (height() - kIconSize) / 2, kIconSize, kIconSize),
                     Qt::AlignCenter, enabled ? QIcon::Normal : QIcon::Disabled);
    }

    painter.setFont(labelFont);
    QColor textColor = palette().color(QPalette::WindowText);
    if (!enabled) {
        textColor.setAlpha(90); // fainter than secondary text: not clickable
    }
    painter.setPen(textColor);
    painter.drawText(QRect(x + iconWidth, 0, width(), height()),
                     Qt::AlignLeft | Qt::AlignVCenter, text());
}

HeaderBar::HeaderBar(QWidget *parent)
    : QWidget(parent)
    , m_switcher(new QWidget(this))
    , m_views(new QButtonGroup(this))
    , m_pausedLabel(new QLabel(tr("Paused"), this))
{
    m_views->setExclusive(true);

    m_sidebarButton = makeIconButton(glyphIcon(Glyph::Sidebar),
                                     tr("Show or hide the device list (F9)"));
    m_sidebarButton->setCheckable(true);
    m_sidebarButton->setChecked(true);
    connect(m_sidebarButton, &PillButton::toggled, this, &HeaderBar::sidebarToggled);

    m_searchButton = makeIconButton(glyphIcon(Glyph::Search), tr("Search (Ctrl+F)"));
    m_searchButton->setCheckable(true);
    connect(m_searchButton, &PillButton::toggled, this, &HeaderBar::searchToggled);

    m_menuButton = makeIconButton(glyphIcon(Glyph::Menu), tr("Main menu"));
    m_menu = new QMenu(this);
    QMenu *menu = m_menu;
    menu->addAction(tr("Preferences"), QKeySequence(Qt::CTRL | Qt::Key_Comma), this,
                    &HeaderBar::preferencesRequested);
    menu->addAction(tr("Keyboard Shortcuts"), QKeySequence(Qt::CTRL | Qt::Key_Question),
                    this, &HeaderBar::shortcutsRequested);
    menu->addSeparator();
    menu->addAction(tr("About Qtmonitor"), this, &HeaderBar::aboutRequested);
    connect(m_menuButton, &PillButton::pressed, this, [this] {
        // Right-aligned under the button, like a GTK popover menu.
        const QPoint corner = m_menuButton->mapToGlobal(
            QPoint(m_menuButton->width(), m_menuButton->height() + 2));
        m_menu->popup(corner - QPoint(m_menu->sizeHint().width(), 0));
        // The menu takes the mouse grab, so the release never reaches the
        // button and it would otherwise stay drawn pressed.
        m_menuButton->setDown(false);
    });

    auto *switcherLayout = new QHBoxLayout(m_switcher);
    switcherLayout->setContentsMargins(0, 0, 0, 0);
    switcherLayout->setSpacing(2);
    connect(m_views, &QButtonGroup::idClicked, this, &HeaderBar::viewRequested);

    m_pausedLabel->setFont(theming::captionFont(font()));
    m_pausedLabel->setVisible(false);

    // The switcher is centred on the window, not on the space left between
    // the side controls: two fixed-width side boxes of equal size keep it
    // there whatever is shown or hidden on either side.
    auto *left = new QWidget(this);
    auto *leftLayout = new QHBoxLayout(left);
    leftLayout->setContentsMargins(0, 0, 0, 0);
    leftLayout->addWidget(m_sidebarButton);
    leftLayout->addStretch(1);

    auto *right = new QWidget(this);
    auto *rightLayout = new QHBoxLayout(right);
    rightLayout->setContentsMargins(0, 0, 0, 0);
    rightLayout->setSpacing(4);
    rightLayout->addStretch(1);
    rightLayout->addWidget(m_pausedLabel);
    rightLayout->addWidget(m_searchButton);
    rightLayout->addWidget(m_menuButton);

    const int sideWidth = 140;
    left->setFixedWidth(sideWidth);
    right->setFixedWidth(sideWidth);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 6, 8, 7); // 1px more below, for the rule
    layout->setSpacing(0);
    layout->addWidget(left);
    layout->addStretch(1);
    layout->addWidget(m_switcher);
    layout->addStretch(1);
    layout->addWidget(right);
}

PillButton *HeaderBar::makeIconButton(const QIcon &icon, const QString &toolTip)
{
    auto *button = new PillButton(icon, QString(), this);
    button->setToolTip(toolTip);
    button->setAccessibleName(toolTip);
    button->setFixedSize(kPillHeight, kPillHeight);
    return button;
}

int HeaderBar::addView(const QIcon &icon, const QString &text, const QString &toolTip)
{
    auto *button = new PillButton(icon, text, m_switcher);
    button->setCheckable(true);
    button->setToolTip(toolTip);
    const int index = int(m_views->buttons().size());
    m_views->addButton(button, index);
    m_switcher->layout()->addWidget(button);
    return index;
}

void HeaderBar::setCurrentView(int index)
{
    if (QAbstractButton *button = m_views->button(index)) {
        button->setChecked(true);
    }
}

void HeaderBar::setSidebarButtonVisible(bool visible)
{
    m_sidebarButton->setVisible(visible);
}

void HeaderBar::setSidebarChecked(bool checked)
{
    m_sidebarButton->setChecked(checked);
}

void HeaderBar::setSearchButtonVisible(bool visible)
{
    m_searchButton->setVisible(visible);
}

void HeaderBar::setSearchChecked(bool checked)
{
    m_searchButton->setChecked(checked);
}

void HeaderBar::setPaused(bool paused)
{
    m_pausedLabel->setVisible(paused);
}

void HeaderBar::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    // A hairline under the header, in the same low-alpha text tint as the
    // pills, separating it from the content without a themed frame.
    QPainter painter(this);
    QColor rule = palette().color(QPalette::WindowText);
    rule.setAlpha(36);
    painter.fillRect(QRect(0, height() - 1, width(), 1), rule);
}

void HeaderBar::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange) {
        update(); // the glyphs and the rule both read the palette
    }
    QWidget::changeEvent(event);
}
