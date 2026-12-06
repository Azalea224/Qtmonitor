#pragma once

#include <QWidget>

class QHBoxLayout;
class QLabel;
class PillButton;

// The heading of a list view, after Mission Center's Apps page: a large
// title ("5 Running Apps") over a caption ("312 Running Processes") at the
// left, and a row of action buttons at the right.
class ViewHeading : public QWidget
{
    Q_OBJECT

public:
    explicit ViewHeading(QWidget *parent = nullptr);

    void setTitle(const QString &title);
    void setSubtitle(const QString &subtitle);

    // Appends a filled text button to the action row.
    PillButton *addButton(const QString &text, const QString &toolTip);
    // Appends any other control (a filter, say) to the action row.
    void addWidget(QWidget *widget);

protected:
    void changeEvent(QEvent *event) override;

private:
    void applyTheme();

    QLabel *m_title;
    QLabel *m_subtitle;
    QHBoxLayout *m_buttons;
};
