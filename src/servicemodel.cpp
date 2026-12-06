#include "servicemodel.h"

#include <QSet>

#include <algorithm>

#include "formatting.h"

namespace {

const QString kUnknown = QStringLiteral("—");

QString formatCpu(double percent)
{
    return percent < 0.0 ? kUnknown : QStringLiteral("%1%").arg(percent, 0, 'f', 1);
}

QString formatMemory(qint64 bytes)
{
    return bytes < 0 ? kUnknown : formatting::bytes(quint64(bytes));
}

bool isLeftAligned(int column)
{
    return column == ServiceModel::Name || column == ServiceModel::Description
        || column == ServiceModel::State;
}

} // namespace

ServiceModel::ServiceModel(QObject *parent)
    : QAbstractItemModel(parent)
{
}

bool ServiceModel::isSectionNode(const void *pointer) const
{
    return pointer == &m_sections[SystemSection] || pointer == &m_sections[UserSection];
}

QModelIndex ServiceModel::index(int row, int column, const QModelIndex &parent) const
{
    if (row < 0 || column < 0 || column >= ColumnCount) {
        return {};
    }
    if (!parent.isValid()) {
        return row < SectionCount ? createIndex(row, column, nullptr) : QModelIndex();
    }
    if (parent.internalPointer() || parent.row() >= SectionCount) {
        return {}; // service rows have no children
    }
    const SectionNode &node = m_sections[parent.row()];
    return row < node.services.size()
        ? createIndex(row, column, const_cast<SectionNode *>(&node))
        : QModelIndex();
}

QModelIndex ServiceModel::parent(const QModelIndex &child) const
{
    if (!child.isValid() || !child.internalPointer()) {
        return {};
    }
    const int section = child.internalPointer() == &m_sections[SystemSection] ? SystemSection
                                                                               : UserSection;
    return createIndex(section, 0, nullptr);
}

int ServiceModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return SectionCount;
    }
    if (parent.column() != 0 || parent.internalPointer() || parent.row() >= SectionCount) {
        return 0;
    }
    return m_sections[parent.row()].services.size();
}

int ServiceModel::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return ColumnCount;
}

Qt::ItemFlags ServiceModel::flags(const QModelIndex &index) const
{
    if (index.isValid() && !index.internalPointer()) {
        return Qt::ItemIsEnabled;
    }
    return QAbstractItemModel::flags(index);
}

const ServiceInfo *ServiceModel::serviceAt(const QModelIndex &index) const
{
    if (!index.isValid() || !isSectionNode(index.internalPointer())) {
        return nullptr;
    }
    const auto *node = static_cast<const SectionNode *>(index.internalPointer());
    return index.row() < node->services.size() ? &node->services.at(index.row()) : nullptr;
}

const ServiceInfo *ServiceModel::find(bool user, const QString &unit) const
{
    const QVector<ServiceInfo> &services =
        m_sections[user ? UserSection : SystemSection].services;
    for (const ServiceInfo &service : services) {
        if (service.unit == unit) {
            return &service;
        }
    }
    return nullptr;
}

int ServiceModel::serviceCount() const
{
    return m_sections[SystemSection].services.size() + m_sections[UserSection].services.size();
}

QString ServiceModel::columnTitle(Column column)
{
    switch (column) {
    case Name:
        return tr("Name");
    case Description:
        return tr("Description");
    case State:
        return tr("State");
    case Pid:
        return tr("PID");
    case Cpu:
        return tr("CPU");
    case Memory:
        return tr("Memory");
    case ColumnCount:
        break;
    }
    return {};
}

QVariant ServiceModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || section < 0 || section >= ColumnCount) {
        return {};
    }
    switch (role) {
    case Qt::DisplayRole:
        return columnTitle(static_cast<Column>(section));
    case TotalRole:
        if (section == Cpu) {
            return formatCpu(m_totalCpu);
        }
        if (section == Memory) {
            return formatMemory(m_totalMemory);
        }
        return QString();
    case Qt::TextAlignmentRole:
        return isLeftAligned(section) ? QVariant(Qt::AlignLeft | Qt::AlignVCenter)
                                      : QVariant(Qt::AlignRight | Qt::AlignVCenter);
    default:
        return {};
    }
}

QVariant ServiceModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const int column = index.column();
    if (role == Qt::TextAlignmentRole) {
        return isLeftAligned(column) ? QVariant(Qt::AlignLeft | Qt::AlignVCenter)
                                     : QVariant(Qt::AlignRight | Qt::AlignVCenter);
    }

    if (!index.internalPointer()) {
        switch (role) {
        case RowKindRole:
            return SectionRow;
        case CategoryRole:
            return -1;
        case Qt::DisplayRole:
        case SortRole:
            if (column != Name) {
                return QString();
            }
            return index.row() == SystemSection ? tr("System services") : tr("User services");
        default:
            return {};
        }
    }

    const ServiceInfo *service = serviceAt(index);
    if (!service) {
        return {};
    }
    switch (role) {
    case RowKindRole:
        return ServiceRow;
    case CategoryRole:
        return int(services::categoryOf(service->activeState, service->subState));
    case Qt::ToolTipRole:
        return service->description.isEmpty() ? service->unit : service->description;
    case SortRole:
        switch (column) {
        case Name:
            return service->unit.toLower();
        case Description:
            return service->description.toLower();
        case State:
            return services::describeState(service->activeState, service->subState);
        case Pid:
            return service->mainPid;
        case Cpu:
            return service->cpuPercent;
        case Memory:
            return service->memoryBytes;
        default:
            return {};
        }
    case Qt::DisplayRole:
        switch (column) {
        case Name:
            return service->unit;
        case Description:
            return service->description;
        case State:
            return services::describeState(service->activeState, service->subState);
        case Pid:
            return service->mainPid > 0 ? QString::number(service->mainPid) : QString();
        case Cpu:
            return formatCpu(service->cpuPercent);
        case Memory:
            return formatMemory(service->memoryBytes);
        default:
            return {};
        }
    default:
        return {};
    }
}

void ServiceModel::syncSection(Section section, QVector<ServiceInfo> &incoming)
{
    QVector<ServiceInfo> &current = m_sections[section].services;
    const QModelIndex parent = createIndex(section, 0, nullptr);

    // Both lists are sorted by unit name. Remove the units that have gone,
    // in runs, which leaves the current list a subsequence of the incoming.
    QSet<QString> live;
    live.reserve(incoming.size());
    for (const ServiceInfo &service : std::as_const(incoming)) {
        live.insert(service.unit);
    }
    for (int row = current.size() - 1; row >= 0; --row) {
        if (live.contains(current.at(row).unit)) {
            continue;
        }
        const int last = row;
        while (row > 0 && !live.contains(current.at(row - 1).unit)) {
            --row;
        }
        beginRemoveRows(parent, row, last);
        current.remove(row, last - row + 1);
        endRemoveRows();
    }

    // Walk both together: matching units are refreshed in place, runs of
    // new ones inserted where they keep the order.
    int row = 0;
    for (int j = 0; j < incoming.size(); ++j) {
        if (row < current.size() && current.at(row).unit == incoming.at(j).unit) {
            current[row] = incoming.at(j);
            ++row;
            continue;
        }
        const int runStart = j;
        while (j < incoming.size()
               && (row >= current.size() || current.at(row).unit != incoming.at(j).unit)) {
            ++j;
        }
        const int count = j - runStart;
        beginInsertRows(parent, row, row + count - 1);
        for (int k = 0; k < count; ++k) {
            current.insert(row + k, incoming.at(runStart + k));
        }
        endInsertRows();
        row += count;
        --j; // the outer ++j re-examines the unit that stopped the run
    }
}

void ServiceModel::setSnapshot(const ServiceSnapshot &snapshot)
{
    QVector<ServiceInfo> system;
    QVector<ServiceInfo> user;
    m_totalCpu = -1.0;
    m_totalMemory = -1;
    m_runningCount = 0;
    // cgroups nest: user@1000.service is a system service whose cgroup holds
    // every user service. A unit inside another listed unit's cgroup is
    // already counted there, so the totals leave it out.
    QStringList groups;
    for (const ServiceInfo &service : snapshot.services) {
        if (!service.controlGroup.isEmpty()) {
            groups.append(service.controlGroup + QLatin1Char('/'));
        }
    }
    const auto nested = [&groups](const QString &group) {
        return std::any_of(groups.cbegin(), groups.cend(), [&group](const QString &outer) {
            return group.size() >= outer.size() && group.startsWith(outer);
        });
    };
    for (const ServiceInfo &service : snapshot.services) {
        (service.user ? user : system).append(service);
        const bool counted = !service.controlGroup.isEmpty() && !nested(service.controlGroup);
        if (counted && service.cpuPercent >= 0.0) {
            m_totalCpu = qMax(m_totalCpu, 0.0) + service.cpuPercent;
        }
        if (counted && service.memoryBytes >= 0) {
            m_totalMemory = qMax<qint64>(m_totalMemory, 0) + service.memoryBytes;
        }
        if (services::categoryOf(service.activeState, service.subState)
            == services::Category::Running) {
            ++m_runningCount;
        }
    }
    const auto byUnit = [](const ServiceInfo &a, const ServiceInfo &b) { return a.unit < b.unit; };
    std::sort(system.begin(), system.end(), byUnit);
    std::sort(user.begin(), user.end(), byUnit);

    syncSection(SystemSection, system);
    syncSection(UserSection, user);

    emit dataChanged(index(0, 0), index(SectionCount - 1, ColumnCount - 1));
    for (int s = 0; s < SectionCount; ++s) {
        const int rows = m_sections[s].services.size();
        if (rows > 0) {
            const QModelIndex parent = index(s, 0);
            emit dataChanged(index(0, 0, parent), index(rows - 1, ColumnCount - 1, parent));
        }
    }
    emit headerDataChanged(Qt::Horizontal, 0, ColumnCount - 1);
}

ServiceFilterProxy::ServiceFilterProxy(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setSortRole(ServiceModel::SortRole);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    setDynamicSortFilter(true);
    // A section is shown while anything in it passes the filter.
    setRecursiveFilteringEnabled(true);
}

void ServiceFilterProxy::setSearchText(const QString &text)
{
    if (m_searchText == text) {
        return;
    }
    beginFilterChange();
    m_searchText = text;
    endFilterChange(Direction::Rows);
}

void ServiceFilterProxy::setCategory(int category)
{
    if (m_category == category) {
        return;
    }
    beginFilterChange();
    m_category = category;
    endFilterChange(Direction::Rows);
}

bool ServiceFilterProxy::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    if (!left.parent().isValid() && !right.parent().isValid()) {
        return sortOrder() == Qt::AscendingOrder ? left.row() < right.row()
                                                 : left.row() > right.row();
    }
    return QSortFilterProxyModel::lessThan(left, right);
}

bool ServiceFilterProxy::filterAcceptsRow(int sourceRow, const QModelIndex &sourceParent) const
{
    const QAbstractItemModel *source = sourceModel();
    if (!source) {
        return false;
    }
    const QModelIndex name = source->index(sourceRow, ServiceModel::Name, sourceParent);
    if (name.data(ServiceModel::RowKindRole).toInt() == ServiceModel::SectionRow) {
        return false;
    }
    if (m_category >= 0 && name.data(ServiceModel::CategoryRole).toInt() != m_category) {
        return false;
    }
    if (m_searchText.isEmpty()) {
        return true;
    }
    for (const int column : {int(ServiceModel::Name), int(ServiceModel::Description)}) {
        if (source->index(sourceRow, column, sourceParent)
                .data(Qt::DisplayRole)
                .toString()
                .contains(m_searchText, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}
