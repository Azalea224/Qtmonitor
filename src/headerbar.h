#pragma once

#include <QAbstractButton>
#include <QVector>
#include <QWidget>

class QButtonGroup;
class QLabel;
class QMenu;

// A header button: icon and optional label, drawn as a rounded pill when
// hovered, pressed or checked. Painted by hand rather than styled, so it
// looks the same under Fusion, Breeze, Kvantum or anything else. With no
// label it is a square icon button. A filled one (setFilled) always shows
// its pill, like an ordinary push button; the views' action rows use those.
class PillButton : public QAbstractButton
{
    Q_OBJECT

public:
    PillButton(const QIcon &icon, const QString &text, QWidget *parent = nullptr);

    void setFilled(bool filled);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    bool m_filled = false;
    bool m_hovered = false;
    // The focus ring is for keyboard users; a window's initial focus or a
    // click must not draw one.
    bool m_keyboardFocus = false;
};

// The window's header, after Mission Center's: a sidebar toggle at the left
// (Performance only), the view switcher centred, and search and the main
// menu at the right.
//
// Server-side decorations are kept on purpose. This is an ordinary widget
// under the window manager's title bar, not a client-side decoration, which
// is what behaves on every compositor — tiling ones included.
class HeaderBar : public QWidget
{
    Q_OBJECT

public:
    explicit HeaderBar(QWidget *parent = nullptr);

    // Returns the index of the new view.
    int addView(const QIcon &icon, const QString &text, const QString &toolTip);
    void setCurrentView(int index);

    void setSidebarButtonVisible(bool visible);
    void setSidebarChecked(bool checked);
    void setSearchButtonVisible(bool visible);
    void setSearchChecked(bool checked);

    // Shows a "Paused" caption while refreshing is held.
    void setPaused(bool paused);

signals:
    void viewRequested(int index);
    void sidebarToggled(bool visible);
    void searchToggled(bool visible);
    void preferencesRequested();
    void shortcutsRequested();
    void aboutRequested();

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    PillButton *makeIconButton(const QIcon &icon, const QString &toolTip);

    QWidget *m_switcher;
    QButtonGroup *m_views;
    PillButton *m_sidebarButton;
    PillButton *m_searchButton;
    PillButton *m_menuButton;
    QMenu *m_menu;
    QLabel *m_pausedLabel;
};
