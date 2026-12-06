#pragma once

#include <QAbstractItemModel>
#include <QSortFilterProxyModel>
#include <QVector>

#include <array>

#include "providers/servicedata.h"

// Two-level model over the service list: two fixed section rows (System
// services, User services), each holding its manager's units by name.
// Updates are diffed rather than reset, so selection and scroll position
// survive each tick, as in ProcessModel.
class ServiceModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Column {
        Name,
        Description,
        State,
        Pid,
        Cpu,
        Memory,
        ColumnCount,
    };

    enum Section {
        SystemSection,
        UserSection,
        SectionCount,
    };

    enum RowKind { SectionRow, ServiceRow };

    static constexpr int SortRole = Qt::UserRole;
    static constexpr int RowKindRole = Qt::UserRole + 1;
    // services::Category as an int; -1 on section rows.
    static constexpr int CategoryRole = Qt::UserRole + 2;
    // Header role: the column's total over every listed service, formatted.
    static constexpr int TotalRole = Qt::UserRole + 3;

    explicit ServiceModel(QObject *parent = nullptr);

    QModelIndex index(int row, int column,
                      const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role) const override;
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    void setSnapshot(const ServiceSnapshot &snapshot);

    // The service a row stands for; nullptr for a section row.
    const ServiceInfo *serviceAt(const QModelIndex &index) const;
    // A service by identity, for a dialog that outlives the selection.
    const ServiceInfo *find(bool user, const QString &unit) const;

    int serviceCount() const;
    int runningCount() const { return m_runningCount; }

    static QString columnTitle(Column column);

private:
    struct SectionNode {
        QVector<ServiceInfo> services; // by unit name
    };

    bool isSectionNode(const void *pointer) const;
    void syncSection(Section section, QVector<ServiceInfo> &incoming);

    std::array<SectionNode, SectionCount> m_sections;
    double m_totalCpu = -1.0;
    qint64 m_totalMemory = -1;
    int m_runningCount = 0;
};

// Search, state filter and sort in front of ServiceModel. Sections are never
// matched themselves and keep their order in both sort directions.
class ServiceFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit ServiceFilterProxy(QObject *parent = nullptr);

    void setSearchText(const QString &text);
    // -1 for every state, else a services::Category.
    void setCategory(int category);

protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QString m_searchText;
    int m_category = -1;
};
