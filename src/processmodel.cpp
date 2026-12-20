#include "processmodel.h"

#include <QCoreApplication>
#include <QSet>

#include <algorithm>

#include "formatting.h"

namespace {

const QString kUnknown = QStringLiteral("—");

QString formatRate(quint64 bytesPerSec, bool accessible)
{
    if (!accessible) {
        // Distinct from "0 B/s": we are not allowed to read this counter.
        return kUnknown;
    }
    if (bytesPerSec == 0) {
        return QStringLiteral("0 B/s");
    }
    return formatting::bytes(bytesPerSec) + QStringLiteral("/s");
}

QString formatPercent(double percent)
{
    return QStringLiteral("%1%").arg(percent, 0, 'f', 1);
}

// A negative share means no GPU backend could measure this process — it
// belongs to another user, or the only card present is driven by something
// that reports nothing per-process. Distinct from a measured 0%.
QString formatGpuPercent(double percent)
{
    return percent < 0.0 ? kUnknown : formatPercent(percent);
}

QString formatGpuMemory(qint64 bytes)
{
    return bytes < 0 ? kUnknown : formatting::bytes(quint64(bytes));
}

bool isLeftAligned(ProcessModel::Column column)
{
    return column == ProcessModel::Name || column == ProcessModel::User
        || column == ProcessModel::State || column == ProcessModel::Command;
}

} // namespace

void ProcessModel::Totals::add(const ProcessInfo &p)
{
    // An unmeasured process (negative GPU figure, unreadable I/O) is left
    // out of the sum rather than counted as 0; a total is unknown only when
    // nothing in it could be measured at all.
    const auto addMeasured = [](auto &total, auto value) {
        if (value >= 0) {
            total = total < 0 ? value : total + value;
        }
    };

    cpuPercent += p.cpuPercent;
    rssBytes += p.rssBytes;
    sharedBytes += p.sharedBytes;
    threads += p.threads;
    if (p.ioAccessible) {
        ioAccessible = true;
        diskReadBytesPerSec += p.diskReadBytesPerSec;
        diskWriteBytesPerSec += p.diskWriteBytesPerSec;
    }
    addMeasured(gpuComputePercent, p.gpuComputePercent);
    addMeasured(gpuVideoPercent, p.gpuVideoPercent);
    addMeasured(gpuMemoryBytes, p.gpuMemoryBytes);
}

ProcessModel::ProcessModel(QObject *parent)
    : QAbstractItemModel(parent)
{
}

ProcessModel::~ProcessModel() = default;

bool ProcessModel::isSectionNode(const void *pointer) const
{
    return pointer == &m_sections[AppsSection] || pointer == &m_sections[ProcessesSection];
}

ProcessModel::Section ProcessModel::sectionOf(const void *node) const
{
    return node == &m_sections[AppsSection] ? AppsSection : ProcessesSection;
}

ProcessModel::Group *ProcessModel::groupOf(const QModelIndex &index) const
{
    if (!index.isValid() || !index.internalPointer()) {
        return nullptr;
    }
    void *pointer = index.internalPointer();
    if (!isSectionNode(pointer)) {
        return static_cast<Group *>(pointer);
    }
    const SectionNode &node = *static_cast<const SectionNode *>(pointer);
    return index.row() < int(node.groups.size()) ? node.groups[index.row()].get()
                                                  : nullptr;
}

QModelIndex ProcessModel::index(int row, int column, const QModelIndex &parent) const
{
    if (row < 0 || column < 0 || column >= ColumnCount) {
        return {};
    }
    if (!parent.isValid()) {
        return row < SectionCount ? createIndex(row, column, nullptr) : QModelIndex();
    }
    if (!parent.internalPointer()) {
        if (parent.row() >= SectionCount) {
            return {};
        }
        const SectionNode &node = m_sections[parent.row()];
        return row < int(node.groups.size())
            ? createIndex(row, column, const_cast<SectionNode *>(&node))
            : QModelIndex();
    }
    if (!isSectionNode(parent.internalPointer())) {
        return {}; // process rows have no children
    }
    Group *group = groupOf(parent);
    if (!group || !group->hasChildren || row >= group->members.size()) {
        return {};
    }
    return createIndex(row, column, group);
}

QModelIndex ProcessModel::parent(const QModelIndex &child) const
{
    if (!child.isValid() || !child.internalPointer()) {
        return {};
    }
    void *pointer = child.internalPointer();
    if (isSectionNode(pointer)) {
        return createIndex(sectionOf(pointer), 0, nullptr);
    }
    const auto *group = static_cast<const Group *>(pointer);
    return createIndex(group->row, 0,
                       const_cast<SectionNode *>(&m_sections[group->section]));
}

int ProcessModel::rowCount(const QModelIndex &parent) const
{
    if (!parent.isValid()) {
        return SectionCount;
    }
    if (parent.column() != 0) {
        return 0;
    }
    if (!parent.internalPointer()) {
        return parent.row() < SectionCount ? int(m_sections[parent.row()].groups.size())
                                           : 0;
    }
    if (!isSectionNode(parent.internalPointer())) {
        return 0;
    }
    const Group *group = groupOf(parent);
    return group && group->hasChildren ? group->members.size() : 0;
}

int ProcessModel::columnCount(const QModelIndex &parent) const
{
    Q_UNUSED(parent);
    return ColumnCount;
}

const ProcessInfo *ProcessModel::processAt(const QModelIndex &index) const
{
    const Group *group = groupOf(index);
    if (!group) {
        return nullptr;
    }
    if (!isSectionNode(index.internalPointer())) {
        return index.row() < group->members.size() ? &group->members.at(index.row())
                                                   : nullptr;
    }
    return group->hasChildren || group->members.isEmpty() ? nullptr
                                                          : &group->members.first();
}

int ProcessModel::appCount() const
{
    return int(m_sections[AppsSection].groups.size());
}

QString ProcessModel::describeState(QChar state)
{
    switch (state.toLatin1()) {
    case 'R':
        return QCoreApplication::translate("ProcessModel", "Running");
    case 'S':
        return QCoreApplication::translate("ProcessModel", "Sleeping");
    case 'D':
        return QCoreApplication::translate("ProcessModel", "Disk wait");
    case 'Z':
        return QCoreApplication::translate("ProcessModel", "Zombie");
    case 'T':
        return QCoreApplication::translate("ProcessModel", "Stopped");
    case 't':
        return QCoreApplication::translate("ProcessModel", "Traced");
    case 'I':
        return QCoreApplication::translate("ProcessModel", "Idle");
    case 'X':
        return QCoreApplication::translate("ProcessModel", "Dead");
    default:
        return QString(state);
    }
}

QString ProcessModel::columnTitle(Column column)
{
    switch (column) {
    case Name:
        return tr("Name");
    case Pid:
        return tr("PID");
    case Cpu:
        return tr("CPU");
    case Memory:
        return tr("Memory");
    case SharedMemory:
        return tr("Shared memory");
    case Disk:
        return tr("Disk");
    case GpuCompute:
        return tr("GPU");
    case GpuMemory:
        return tr("GPU memory");
    case User:
        return tr("User");
    case State:
        return tr("State");
    case Nice:
        return tr("Nice");
    case Threads:
        return tr("Threads");
    case DiskRead:
        return tr("Disk read");
    case DiskWrite:
        return tr("Disk write");
    case GpuVideo:
        return tr("GPU video");
    case Command:
        return tr("Command line");
    case ColumnCount:
        break;
    }
    return {};
}

QString ProcessModel::columnDescription(Column column)
{
    switch (column) {
    case Name:
        return tr("The app, or the process's own name. An app stands for every "
                  "process it started; expand it to see them.");
    case Pid:
        return tr("Process ID: the number the kernel knows the process by. An app "
                  "shows the ID of its main process.");
    case Cpu:
        return tr("Share of the whole machine's processor time, over the last "
                  "update. 100% is every core fully busy, so one busy thread on a "
                  "16-thread processor reads about 6%.");
    case Memory:
        return tr("Resident memory (RSS): the RAM the process occupies right now, "
                  "including pages it shares with other processes.\n\n"
                  "The figure under the heading is the memory in use on the whole "
                  "system, the same reading as on the Performance view. It is not "
                  "the sum of the rows, which would count every shared page once "
                  "per process and leave out what the kernel holds.");
    case SharedMemory:
        return tr("The part of Memory that other processes can share: mapped "
                  "files, such as libraries, and shared memory segments.");
    case Disk:
        return tr("Bytes read from and written to storage per second, added "
                  "together. Shown as — for another user's process, whose I/O "
                  "counters cannot be read.");
    case GpuCompute:
        return tr("Share of the GPU's graphics and compute engines the process is "
                  "using. Shown as — where it cannot be measured.");
    case GpuMemory:
        return tr("Video memory the process has allocated on the GPU.");
    case User:
        return tr("The user the process runs as.");
    case State:
        return tr("What the process is doing: running, sleeping, waiting for the "
                  "disk, stopped, or a zombie that has exited and waits for its "
                  "parent to collect it.");
    case Nice:
        return tr("Scheduling priority, from -20 (most favoured) to 19 (least). "
                  "0 is the default.");
    case Threads:
        return tr("How many threads the process has.");
    case DiskRead:
        return tr("Bytes read from storage per second.");
    case DiskWrite:
        return tr("Bytes written to storage per second.");
    case GpuVideo:
        return tr("Share of the GPU's video encoder and decoder the process is "
                  "using.");
    case Command:
        return tr("The command the process was started with, arguments included.");
    case ColumnCount:
        break;
    }
    return {};
}

bool ProcessModel::columnHiddenByDefault(Column column)
{
    return column >= User;
}

QString ProcessModel::formatTotal(const Totals &totals, Column column)
{
    switch (column) {
    case Cpu:
        return formatPercent(totals.cpuPercent);
    case Memory:
        return formatting::bytes(totals.rssBytes);
    case SharedMemory:
        return formatting::bytes(totals.sharedBytes);
    case Disk:
        return formatRate(totals.diskReadBytesPerSec + totals.diskWriteBytesPerSec,
                          totals.ioAccessible);
    case DiskRead:
        return formatRate(totals.diskReadBytesPerSec, totals.ioAccessible);
    case DiskWrite:
        return formatRate(totals.diskWriteBytesPerSec, totals.ioAccessible);
    case GpuCompute:
        return formatGpuPercent(totals.gpuComputePercent);
    case GpuVideo:
        return formatGpuPercent(totals.gpuVideoPercent);
    case GpuMemory:
        return formatGpuMemory(totals.gpuMemoryBytes);
    case Threads:
        return QString::number(totals.threads);
    default:
        return {};
    }
}

QVariant ProcessModel::headerData(int section, Qt::Orientation orientation,
                                  int role) const
{
    if (orientation != Qt::Horizontal || section < 0 || section >= ColumnCount) {
        return {};
    }
    const auto column = static_cast<Column>(section);
    switch (role) {
    case Qt::DisplayRole:
        return columnTitle(column);
    case TotalRole:
        if (column == Memory && m_memUsedBytes > 0) {
            return tr("%1 GiB").arg(formatting::gib(m_memUsedBytes));
        }
        return formatTotal(m_totals, column);
    case Qt::ToolTipRole:
        // Rich text is what makes Qt wrap a tooltip instead of drawing one
        // long line.
        return QStringLiteral("<qt>%1</qt>")
            .arg(columnDescription(column).toHtmlEscaped().replace(
                QLatin1Char('\n'), QLatin1String("<br>")));
    case Qt::TextAlignmentRole:
        return isLeftAligned(column) ? QVariant(Qt::AlignLeft | Qt::AlignVCenter)
                                     : QVariant(Qt::AlignRight | Qt::AlignVCenter);
    default:
        return {};
    }
}

Qt::ItemFlags ProcessModel::flags(const QModelIndex &index) const
{
    if (index.isValid() && !index.internalPointer()) {
        return Qt::ItemIsEnabled;
    }
    return QAbstractItemModel::flags(index);
}

QVariant ProcessModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid()) {
        return {};
    }
    const auto column = static_cast<Column>(index.column());

    if (role == Qt::TextAlignmentRole) {
        return isLeftAligned(column) ? QVariant(Qt::AlignLeft | Qt::AlignVCenter)
                                     : QVariant(Qt::AlignRight | Qt::AlignVCenter);
    }

    if (!index.internalPointer()) {
        return index.row() < SectionCount
            ? sectionData(static_cast<Section>(index.row()), column, role)
            : QVariant();
    }

    const Group *group = groupOf(index);
    if (!group) {
        return {};
    }
    const bool groupRow = isSectionNode(index.internalPointer());
    const bool appGroup = group->section == AppsSection;

    if (role == AppIdRole) {
        return appGroup ? group->key.first : QString();
    }
    if (groupRow && appGroup) {
        // An app row is named and iconed after its desktop entry even when
        // it is a single process; the remaining columns come from that
        // process or from the group totals.
        switch (role) {
        case RowKindRole:
            return AppRow;
        case IconNameRole:
            return group->appIcon;
        case Qt::DisplayRole:
            if (column == Name) {
                return group->appName;
            }
            break;
        case SortRole:
            if (column == Name) {
                return group->appName.toLower();
            }
            break;
        case Qt::ToolTipRole:
            return group->members.size() > 1
                ? tr("%1: %n process(es)", "group tooltip", group->members.size())
                      .arg(group->appName)
                : group->appName;
        default:
            break;
        }
    }

    if (const ProcessInfo *p = processAt(index)) {
        if (role == RowKindRole) {
            return ProcessRow;
        }
        return processData(*p, column, role);
    }
    return groupData(*group, column, role);
}

QVariant ProcessModel::sectionData(Section section, Column column, int role) const
{
    switch (role) {
    case RowKindRole:
        return SectionRow;
    case PidRole:
    case StartTicksRole:
        return 0;
    case KernelThreadRole:
        return false;
    case Qt::DisplayRole:
    case SortRole:
        if (column != Name) {
            return QString();
        }
        return section == AppsSection ? tr("Apps") : tr("Processes");
    default:
        return {};
    }
}

QVariant ProcessModel::processData(const ProcessInfo &p, Column column, int role) const
{
    if (role == PidRole) {
        return p.pid;
    }
    if (role == KernelThreadRole) {
        return p.isKernelThread;
    }
    if (role == StartTicksRole) {
        return p.startTicks;
    }

    if (role == Qt::ToolTipRole) {
        // Kernel threads have no cmdline, so fall back to something useful.
        return p.command.isEmpty()
            ? tr("%1 (kernel thread, PID %2)").arg(p.name).arg(p.pid)
            : p.command;
    }

    // Raw values for sorting; the proxy compares these instead of the text.
    if (role == SortRole) {
        switch (column) {
        case Name:
            return p.name.toLower();
        case Pid:
            return p.pid;
        case Cpu:
            return p.cpuPercent;
        case Memory:
            return p.rssBytes;
        case SharedMemory:
            return p.sharedBytes;
        case Disk:
            return p.ioAccessible ? qint64(p.diskReadBytesPerSec + p.diskWriteBytesPerSec)
                                  : qint64(-1);
        case GpuCompute:
            return p.gpuComputePercent;
        case GpuMemory:
            return p.gpuMemoryBytes;
        case User:
            return p.user;
        case State:
            return describeState(p.state);
        case Nice:
            return p.nice;
        case Threads:
            return p.threads;
        case DiskRead:
            return p.diskReadBytesPerSec;
        case DiskWrite:
            return p.diskWriteBytesPerSec;
        case GpuVideo:
            return p.gpuVideoPercent;
        case Command:
            return p.command;
        case ColumnCount:
            break;
        }
        return {};
    }

    if (role != Qt::DisplayRole) {
        return {};
    }

    switch (column) {
    case Name:
        return p.name;
    case Pid:
        return p.pid;
    case Cpu:
        return formatPercent(p.cpuPercent);
    case Memory:
        return formatting::bytes(p.rssBytes);
    case SharedMemory:
        return formatting::bytes(p.sharedBytes);
    case Disk:
        return formatRate(p.diskReadBytesPerSec + p.diskWriteBytesPerSec, p.ioAccessible);
    case GpuCompute:
        return formatGpuPercent(p.gpuComputePercent);
    case GpuMemory:
        return formatGpuMemory(p.gpuMemoryBytes);
    case User:
        return p.user;
    case State:
        return describeState(p.state);
    case Nice:
        return p.nice;
    case Threads:
        return p.threads;
    case DiskRead:
        return formatRate(p.diskReadBytesPerSec, p.ioAccessible);
    case DiskWrite:
        return formatRate(p.diskWriteBytesPerSec, p.ioAccessible);
    case GpuVideo:
        return formatGpuPercent(p.gpuVideoPercent);
    case Command:
        return p.command;
    case ColumnCount:
        break;
    }
    return {};
}

QVariant ProcessModel::groupData(const Group &group, Column column, int role) const
{
    const QVector<ProcessInfo> &members = group.members;
    const bool appGroup = group.section == AppsSection;
    if (role == RowKindRole) {
        return appGroup ? AppRow : GroupRow;
    }
    // Mid-diff, a group whose every pid was replaced is briefly empty, and
    // the recursive proxy re-filters it right then. Only its key is known.
    if (members.isEmpty()) {
        if (column == Name && (role == Qt::DisplayRole || role == SortRole)) {
            const QString name = appGroup ? group.appName : group.key.first;
            return role == SortRole ? name.toLower() : name;
        }
        if (role == KernelThreadRole) {
            return group.key.second;
        }
        return role == PidRole || role == StartTicksRole ? QVariant(0) : QVariant();
    }
    const ProcessInfo &first = members.first();
    const ProcessInfo &main = members.at(std::min(group.mainMember, int(members.size()) - 1));

    // A name group has no PID of its own: it cannot be signalled as one
    // process, so Stop stays disabled until a child row is picked. An app
    // is stopped through its main process.
    if (role == PidRole) {
        return appGroup ? main.pid : 0;
    }
    if (role == StartTicksRole) {
        return appGroup ? main.startTicks : 0;
    }
    if (role == KernelThreadRole) {
        return group.key.second;
    }
    if (role == Qt::ToolTipRole) {
        return tr("%1: %n process(es)", "group tooltip", members.size()).arg(first.name);
    }
    if (role != Qt::DisplayRole && role != SortRole) {
        return {};
    }
    const bool sorting = role == SortRole;
    const Totals &t = group.totals;

    // A column shows a value when every member agrees on it, and is left
    // blank rather than guessed when they differ.
    const auto allSame = [&members](auto field) {
        return std::all_of(members.cbegin(), members.cend(),
                           [&](const ProcessInfo &p) { return field(p) == field(members.first()); });
    };

    switch (column) {
    case Name:
        if (appGroup) {
            return sorting ? group.appName.toLower() : group.appName;
        }
        return sorting ? QVariant(first.name.toLower())
                       : QVariant(QStringLiteral("%1  (%2)").arg(first.name)
                                      .arg(members.size()));
    case Pid:
        if (appGroup) {
            return sorting ? QVariant(main.pid) : QVariant(main.pid);
        }
        // Lowest member pid, so sorting by PID still orders groups sensibly.
        return sorting ? QVariant(first.pid) : QVariant(QString());
    case Cpu:
        return sorting ? QVariant(t.cpuPercent) : QVariant(formatPercent(t.cpuPercent));
    case Memory:
        return sorting ? QVariant(t.rssBytes) : QVariant(formatting::bytes(t.rssBytes));
    case SharedMemory:
        return sorting ? QVariant(t.sharedBytes) : QVariant(formatting::bytes(t.sharedBytes));
    case Disk:
        if (sorting) {
            return t.ioAccessible ? qint64(t.diskReadBytesPerSec + t.diskWriteBytesPerSec)
                                  : qint64(-1);
        }
        return formatTotal(t, Disk);
    case GpuCompute:
        return sorting ? QVariant(t.gpuComputePercent)
                       : QVariant(formatGpuPercent(t.gpuComputePercent));
    case GpuMemory:
        return sorting ? QVariant(t.gpuMemoryBytes)
                       : QVariant(formatGpuMemory(t.gpuMemoryBytes));
    case User:
        if (allSame([](const ProcessInfo &p) { return p.uid; })) {
            return first.user;
        }
        return sorting ? QVariant(QString())
                       : QVariant(tr("%n user(s)", "", [&members] {
                             QSet<uint> uids;
                             for (const ProcessInfo &p : members) {
                                 uids.insert(p.uid);
                             }
                             return int(uids.size());
                         }()));
    case State:
        return allSame([](const ProcessInfo &p) { return p.state; })
            ? describeState(first.state)
            : QString();
    case Nice:
        if (allSame([](const ProcessInfo &p) { return p.nice; })) {
            return first.nice;
        }
        return sorting ? QVariant(first.nice) : QVariant(QString());
    case Threads:
        return t.threads;
    case DiskRead:
        return sorting ? QVariant(t.diskReadBytesPerSec) : QVariant(formatTotal(t, DiskRead));
    case DiskWrite:
        return sorting ? QVariant(t.diskWriteBytesPerSec) : QVariant(formatTotal(t, DiskWrite));
    case GpuVideo:
        return sorting ? QVariant(t.gpuVideoPercent)
                       : QVariant(formatGpuPercent(t.gpuVideoPercent));
    case Command:
        return appGroup ? main.command : QString();
    case ColumnCount:
        break;
    }
    return {};
}

void ProcessModel::refreshGroup(Group &group)
{
    group.totals = Totals();
    for (const ProcessInfo &p : std::as_const(group.members)) {
        group.totals.add(p);
    }
    if (group.section != AppsSection || group.members.isEmpty()) {
        return;
    }
    // The main process is the earliest-started root the provider marked;
    // failing that, the earliest member.
    int best = -1;
    for (int i = 0; i < group.members.size(); ++i) {
        const ProcessInfo &p = group.members.at(i);
        if (best < 0) {
            best = i;
            continue;
        }
        const ProcessInfo &current = group.members.at(best);
        if (p.isAppRoot != current.isAppRoot) {
            if (p.isAppRoot) {
                best = i;
            }
            continue;
        }
        if (p.startTicks < current.startTicks) {
            best = i;
        }
    }
    group.mainMember = best;
    const ProcessInfo &main = group.members.at(best);
    group.appName = main.appName.isEmpty() ? group.key.first : main.appName;
    group.appIcon = main.appIcon;
}

void ProcessModel::reindexGroups(Section section, int from)
{
    auto &groups = m_sections[section].groups;
    for (int row = from; row < int(groups.size()); ++row) {
        groups[row]->row = row;
    }
}

void ProcessModel::syncMembers(Group &group, QVector<ProcessInfo> &incoming)
{
    const QModelIndex groupIndex =
        createIndex(group.row, 0, &m_sections[group.section]);
    const bool wantChildren = incoming.size() > 1;

    // Becoming or ceasing to be a group swaps the whole child list at once.
    if (!wantChildren) {
        if (group.hasChildren) {
            beginRemoveRows(groupIndex, 0, group.members.size() - 1);
            group.members = std::move(incoming);
            group.hasChildren = false;
            endRemoveRows();
        } else {
            group.members = std::move(incoming);
        }
        return;
    }
    if (!group.hasChildren) {
        beginInsertRows(groupIndex, 0, incoming.size() - 1);
        group.members = std::move(incoming);
        group.hasChildren = true;
        endInsertRows();
        return;
    }

    // Both lists are sorted by pid. Remove the exited processes first, which
    // leaves the current list as a subsequence of the incoming one.
    QVector<ProcessInfo> &current = group.members;
    QSet<int> livePids;
    livePids.reserve(incoming.size());
    for (const ProcessInfo &p : std::as_const(incoming)) {
        livePids.insert(p.pid);
    }

    for (int row = current.size() - 1; row >= 0; --row) {
        if (livePids.contains(current.at(row).pid)) {
            continue;
        }
        const int last = row;
        while (row > 0 && !livePids.contains(current.at(row - 1).pid)) {
            --row;
        }
        beginRemoveRows(groupIndex, row, last);
        current.remove(row, last - row + 1);
        endRemoveRows();
    }

    // Walk both lists together: matching pids are refreshed in place, and
    // runs of new pids are inserted at the position that keeps pid order.
    int row = 0;
    for (int j = 0; j < incoming.size(); ++j) {
        if (row < current.size() && current.at(row).pid == incoming.at(j).pid) {
            current[row] = incoming.at(j);
            ++row;
            continue;
        }
        const int runStart = j;
        while (j < incoming.size()
               && (row >= current.size() || current.at(row).pid != incoming.at(j).pid)) {
            ++j;
        }
        const int count = j - runStart;
        beginInsertRows(groupIndex, row, row + count - 1);
        for (int k = 0; k < count; ++k) {
            current.insert(row + k, incoming.at(runStart + k));
        }
        endInsertRows();
        row += count;
        --j; // the outer ++j re-examines the row that stopped the run
    }
}

void ProcessModel::syncSection(Section section,
                               std::map<GroupKey, QVector<ProcessInfo>> &incoming)
{
    auto &groups = m_sections[section].groups;
    const QModelIndex sectionIndex = createIndex(section, 0, nullptr);

    // Remove the groups that have gone, in contiguous runs.
    for (int row = int(groups.size()) - 1; row >= 0; --row) {
        if (incoming.count(groups[row]->key)) {
            continue;
        }
        const int last = row;
        while (row > 0 && !incoming.count(groups[row - 1]->key)) {
            --row;
        }
        beginRemoveRows(sectionIndex, row, last);
        groups.erase(groups.begin() + row, groups.begin() + last + 1);
        reindexGroups(section, row);
        endRemoveRows();
    }

    // Walk both key-sorted lists together: surviving groups have their
    // members diffed in place, and runs of new keys are inserted where they
    // keep the order.
    int row = 0;
    for (auto it = incoming.begin(); it != incoming.end(); ++it) {
        if (row < int(groups.size()) && groups[row]->key == it->first) {
            Group &group = *groups[row];
            syncMembers(group, it->second);
            refreshGroup(group);
            ++row;
            continue;
        }
        std::vector<std::unique_ptr<Group>> run;
        while (it != incoming.end()
               && (row >= int(groups.size()) || groups[row]->key != it->first)) {
            auto group = std::make_unique<Group>();
            group->key = it->first;
            group->section = section;
            group->members = std::move(it->second);
            group->hasChildren = group->members.size() > 1;
            refreshGroup(*group);
            run.push_back(std::move(group));
            ++it;
        }
        const int count = int(run.size());
        beginInsertRows(sectionIndex, row, row + count - 1);
        groups.insert(groups.begin() + row, std::make_move_iterator(run.begin()),
                      std::make_move_iterator(run.end()));
        reindexGroups(section, row);
        endInsertRows();
        row += count;
        if (it == incoming.end()) {
            break;
        }
        --it; // the loop's ++it re-examines the key that stopped the run
    }
}

void ProcessModel::emitAllChanged()
{
    // Coarse notifications: the view only repaints visible rows, so this is
    // cheaper than tracking which cells actually moved. Children are only
    // announced where there are any.
    emit dataChanged(index(0, 0), index(SectionCount - 1, ColumnCount - 1));
    for (int s = 0; s < SectionCount; ++s) {
        const auto &groups = m_sections[s].groups;
        if (groups.empty()) {
            continue;
        }
        const QModelIndex sectionIndex = index(s, 0);
        emit dataChanged(index(0, 0, sectionIndex),
                         index(int(groups.size()) - 1, ColumnCount - 1, sectionIndex));
        for (const auto &group : groups) {
            if (group->hasChildren) {
                const QModelIndex parent = createIndex(group->row, 0, &m_sections[s]);
                emit dataChanged(index(0, 0, parent),
                                 index(group->members.size() - 1, ColumnCount - 1, parent));
            }
        }
    }
    emit headerDataChanged(Qt::Horizontal, 0, ColumnCount - 1);
}

void ProcessModel::setSnapshot(const ProcessSnapshot &snapshot)
{
    // Bucket the flat, pid-sorted snapshot by key. std::map keeps the keys
    // in the same order the groups are held in, and each bucket stays
    // pid-sorted because the snapshot already is.
    std::map<GroupKey, QVector<ProcessInfo>> apps;
    std::map<GroupKey, QVector<ProcessInfo>> processes;
    m_totals = Totals();
    for (const ProcessInfo &p : snapshot.processes) {
        m_totals.add(p);
        if (!p.appId.isEmpty() && !p.isKernelThread) {
            apps[{p.appId, false}].append(p);
        } else {
            processes[{p.name, p.isKernelThread}].append(p);
        }
    }
    m_processCount = snapshot.processes.size();
    m_memUsedBytes = snapshot.memUsedBytes;

    syncSection(AppsSection, apps);
    syncSection(ProcessesSection, processes);
    emitAllChanged();
}

ProcessFilterProxy::ProcessFilterProxy(QObject *parent)
    : QSortFilterProxyModel(parent)
{
    setSortRole(ProcessModel::SortRole);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    // Rows are re-sorted as values change rather than only on click, so a
    // CPU-sorted table keeps the busiest process at the top.
    setDynamicSortFilter(true);
    // A search that matches one child (typing a PID) still shows its group,
    // and a group that matches by name shows all of its children.
    setRecursiveFilteringEnabled(true);
    setAutoAcceptChildRows(true);
}

void ProcessFilterProxy::setSearchText(const QString &text)
{
    if (m_searchText == text) {
        return;
    }
    // begin/endFilterChange must bracket the criteria change; only rows are
    // filtered, so the column pass is skipped.
    beginFilterChange();
    m_searchText = text;
    endFilterChange(Direction::Rows);
}

void ProcessFilterProxy::setShowKernelThreads(bool show)
{
    if (m_showKernelThreads == show) {
        return;
    }
    beginFilterChange();
    m_showKernelThreads = show;
    endFilterChange(Direction::Rows);
}

bool ProcessFilterProxy::lessThan(const QModelIndex &left, const QModelIndex &right) const
{
    // Sections stay Apps-then-Processes in either sort order. The view
    // reverses lessThan for a descending sort, so the pin is reversed too.
    if (!left.parent().isValid() && !right.parent().isValid()) {
        return sortOrder() == Qt::AscendingOrder ? left.row() < right.row()
                                                 : left.row() > right.row();
    }
    return QSortFilterProxyModel::lessThan(left, right);
}

bool ProcessFilterProxy::filterAcceptsRow(int sourceRow,
                                          const QModelIndex &sourceParent) const
{
    const QAbstractItemModel *source = sourceModel();
    if (!source) {
        return false;
    }

    const QModelIndex first = source->index(sourceRow, ProcessModel::Name, sourceParent);
    // A section is shown through its rows, never on its own: an empty
    // section disappears, and typing "apps" does not match every app.
    if (first.data(ProcessModel::RowKindRole).toInt() == ProcessModel::SectionRow) {
        return false;
    }
    if (!m_showKernelThreads && first.data(ProcessModel::KernelThreadRole).toBool()) {
        return false;
    }

    if (m_searchText.isEmpty()) {
        return true;
    }

    // Match on the fields a user would actually search by, so typing a
    // number finds a PID and typing a path finds it in the command line.
    static constexpr ProcessModel::Column searched[] = {
        ProcessModel::Name,
        ProcessModel::Pid,
        ProcessModel::User,
        ProcessModel::Command,
    };
    for (const ProcessModel::Column column : searched) {
        // A group's Name is displayed with its member count appended, so
        // match the bare name instead, or typing "3" would find every group
        // of three.
        const int role = column == ProcessModel::Name ? ProcessModel::SortRole
                                                      : Qt::DisplayRole;
        const QString value = source->index(sourceRow, column, sourceParent)
                                  .data(role)
                                  .toString();
        if (value.contains(m_searchText, Qt::CaseInsensitive)) {
            return true;
        }
    }
    return false;
}
