#include "viewheading.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

#include "../headerbar.h"
#include "theming.h"

ViewHeading::ViewHeading(QWidget *parent)
    : QWidget(parent)
    , m_title(new QLabel(this))
    , m_subtitle(new QLabel(this))
    , m_buttons(new QHBoxLayout)
{
    m_title->setFont(theming::title1Font(font()));
    m_title->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_subtitle->setTextInteractionFlags(Qt::TextSelectableByMouse);

    auto *text = new QVBoxLayout;
    text->setContentsMargins(0, 0, 0, 0);
    text->setSpacing(0);
    text->addWidget(m_title);
    text->addWidget(m_subtitle);

    m_buttons->setContentsMargins(0, 0, 0, 0);
    m_buttons->setSpacing(6);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(text);
    layout->addStretch(1);
    layout->addLayout(m_buttons);

    applyTheme();
}

void ViewHeading::setTitle(const QString &title)
{
    m_title->setText(title);
}

void ViewHeading::setSubtitle(const QString &subtitle)
{
    m_subtitle->setText(subtitle);
}

PillButton *ViewHeading::addButton(const QString &text, const QString &toolTip)
{
    auto *button = new PillButton(QIcon(), text, this);
    button->setFilled(true);
    button->setToolTip(toolTip);
    button->setFocusPolicy(Qt::StrongFocus);
    m_buttons->addWidget(button);
    return button;
}

void ViewHeading::addWidget(QWidget *widget)
{
    m_buttons->addWidget(widget);
}

void ViewHeading::applyTheme()
{
    theming::markSecondary(m_subtitle, palette());
}

void ViewHeading::changeEvent(QEvent *event)
{
    if (event->type() == QEvent::PaletteChange) {
        applyTheme();
    } else if (event->type() == QEvent::FontChange) {
        m_title->setFont(theming::title1Font(font()));
    }
    QWidget::changeEvent(event);
}
