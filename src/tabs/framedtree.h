#pragma once

#include <QHash>
#include <QHeaderView>
#include <QIcon>
#include <QStyledItemDelegate>
#include <QTreeView>

// A list in a rounded card, after Mission Center's Apps and Services pages:
// a two-line column header (title, then the column's total), roomy rows, a
// palette-derived selection tint, and optionally top-level rows that act as
// always-open section headings ("Apps", "Processes").
//
// Everything is painted from the palette, so it looks the same under any
// widget style.

// An icon from a desktop entry's Icon= value: a theme name or an absolute
// path. `fallback` when it cannot be resolved.
QIcon resolveIcon(const QString &name, const QIcon &fallback);

class TotalsHeader : public QHeaderView
{
    Q_OBJECT

public:
    // `totalRole` is the headerData role holding each column's total; a
    // negative role gives a one-line header.
    explicit TotalsHeader(int totalRole, QWidget *parent = nullptr);

    QSize sizeHint() const override;

protected:
    void paintSection(QPainter *painter, const QRect &rect, int logicalIndex) const override;
    QSize sectionSizeFromContents(int logicalIndex) const override;

private:
    int m_totalRole;
};

class FramedTreeDelegate : public QStyledItemDelegate
{
    Q_OBJECT

public:
    explicit FramedTreeDelegate(QObject *parent = nullptr);

    void setSectionRows(bool sections) { m_sectionRows = sections; }
    // A data role holding an icon theme name or an absolute path. Rows that
    // return a string for it get that icon, or `fallback` when the name
    // cannot be resolved; rows that return nothing get no icon.
    void setIconRole(int role, const QIcon &fallback);

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &index) const override;

protected:
    void initStyleOption(QStyleOptionViewItem *option, const QModelIndex &index) const override;

private:
    bool isSection(const QModelIndex &index) const;
    QIcon iconFor(const QString &name) const;

    bool m_sectionRows = false;
    int m_iconRole = -1;
    QIcon m_fallbackIcon;
    mutable QHash<QString, QIcon> m_icons;
};

class FramedTreeView : public QTreeView
{
    Q_OBJECT

public:
    explicit FramedTreeView(QWidget *parent = nullptr);

    // Top-level rows become section headings: always expanded, with no
    // branch arrow.
    void setSectionRows(bool sections);
    void expandSections();
    // Collapses everything but the sections.
    void collapseGroups();

    // `column` takes whatever width the other visible columns leave, as
    // QHeaderView::Stretch would, but never less than `minimumWidth`:
    // past that the view scrolls sideways rather than eliding the column
    // that names each row. Call it after restoring a saved header state.
    void setStretchColumn(int column, int minimumWidth);

    void setModel(QAbstractItemModel *model) override;

protected:
    void updateGeometries() override;
    void drawBranches(QPainter *painter, const QRect &rect,
                      const QModelIndex &index) const override;
    void rowsAboutToBeRemoved(const QModelIndex &parent, int start, int end) override;

private:
    void fitStretchColumn();

    bool m_sectionRows = false;
    int m_stretchColumn = -1;
    int m_stretchMinimum = 0;
    bool m_fitting = false;
    QMetaObject::Connection m_sectionResized;
    // When the selected row goes away, Qt moves the selection to a
    // neighbour. Here that would arm Stop for a process or service the user
    // never picked, so the selection is cleared instead.
    bool m_clearCurrent = false;
};

class FramedTree : public QWidget
{
    Q_OBJECT

public:
    explicit FramedTree(int totalRole, QWidget *parent = nullptr);

    FramedTreeView *view() const { return m_view; }
    TotalsHeader *header() const { return m_header; }
    FramedTreeDelegate *delegate() const { return m_delegate; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void changeEvent(QEvent *event) override;

private:
    void applyPalette();

    FramedTreeView *m_view;
    TotalsHeader *m_header;
    FramedTreeDelegate *m_delegate;
};
