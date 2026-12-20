#pragma once

#include <QAbstractItemModel>
#include <QSortFilterProxyModel>
#include <QVector>

#include <array>
#include <map>
#include <memory>
#include <utility>
#include <vector>

#include "providers/processprovider.h"

// Three-level model over the process list, after Mission Center's Apps view:
//
//   Apps ─┬─ Firefox ─┬─ firefox (pid)      section → app → its processes
//         │           └─ …
//   Processes ─┬─ bash (3) ─┬─ bash (pid)   section → name group → processes
//              └─ sshd (pid)
//
// The two section rows always exist in the model, empty or not, so the view
// never has to re-create them. Under Apps, processes are grouped by the app
// the provider assigned them (appidentity); everything else is grouped by
// name under Processes. A group with a single process is shown as that
// process directly, with no child row.
//
// Updates are diffed against the previous snapshot rather than reset, at
// every level, so selection, scroll position, sort order and which groups are
// expanded all survive each tick.
class ProcessModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Column {
        Name,
        Pid,
        Cpu,
        Memory,
        SharedMemory,
        Disk,
        GpuCompute,
        GpuMemory,
        // Offered through the header menu, hidden by default.
        User,
        State,
        Nice,
        Threads,
        DiskRead,
        DiskWrite,
        GpuVideo,
        Command,
        ColumnCount,
    };

    enum Section {
        AppsSection,
        ProcessesSection,
        SectionCount,
    };

    enum RowKind {
        SectionRow,
        AppRow,     // an app, whether it has one process or several
        GroupRow,   // several processes sharing a name, outside any app
        ProcessRow, // one process: a child row, or a lone name
    };

    // Sorting must compare raw numbers, not the formatted strings, or "9.9%"
    // would sort above "10.0%" and "1 GiB" below "999 MiB".
    static constexpr int SortRole = Qt::UserRole;
    // An app row carries its main process, so it can be stopped as one; a
    // name group and a section carry 0.
    static constexpr int PidRole = Qt::UserRole + 1;
    static constexpr int KernelThreadRole = Qt::UserRole + 2;
    // Passed to the privileged pkexec script so it can reject a reused PID.
    static constexpr int StartTicksRole = Qt::UserRole + 3;
    static constexpr int RowKindRole = Qt::UserRole + 4;
    // Icon theme name or absolute path from the app's desktop entry. The
    // model stays QtCore-only; the view turns this into a QIcon.
    static constexpr int IconNameRole = Qt::UserRole + 5;
    // The app a row belongs to (empty outside Apps), for the inspector.
    static constexpr int AppIdRole = Qt::UserRole + 6;
    // Header role: the column's total over every process, formatted. Memory
    // is the exception: its heading is the system's memory in use, the same
    // reading the Performance view shows (see ProcessSnapshot::memUsedBytes).
    static constexpr int TotalRole = Qt::UserRole + 7;

    // Summed over a set of processes. Values no member could be measured
    // for stay unknown (negative, or ioAccessible false) instead of 0.
    struct Totals {
        double cpuPercent = 0.0;
        quint64 rssBytes = 0;
        quint64 sharedBytes = 0;
        int threads = 0;
        quint64 diskReadBytesPerSec = 0;
        quint64 diskWriteBytesPerSec = 0;
        bool ioAccessible = false; // for at least one member
        double gpuComputePercent = -1.0;
        double gpuVideoPercent = -1.0;
        qint64 gpuMemoryBytes = -1;

        void add(const ProcessInfo &p);
    };

    explicit ProcessModel(QObject *parent = nullptr);
    ~ProcessModel() override;

    QModelIndex index(int row, int column,
                      const QModelIndex &parent = QModelIndex()) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    int columnCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation,
                        int role) const override;
    // Section rows are headings: enabled, never selectable.
    Qt::ItemFlags flags(const QModelIndex &index) const override;

    void setSnapshot(const ProcessSnapshot &snapshot);

    // The single process an index stands for: a child row, or a group row
    // with only one process. nullptr for sections and multi-process groups.
    const ProcessInfo *processAt(const QModelIndex &index) const;

    int appCount() const;
    int processCount() const { return m_processCount; }
    const Totals &totals() const { return m_totals; }

    static QString columnTitle(Column column);
    // What the column's values mean, in a sentence or two of plain text: the
    // header's tooltip, and the one on its entry in the column menu.
    static QString columnDescription(Column column);
    // Linux process states, spelled out rather than left as single letters.
    static QString describeState(QChar state);
    static bool columnHiddenByDefault(Column column);
    // Text for a total: "—" when nothing could be measured.
    static QString formatTotal(const Totals &totals, Column column);

private:
    // Under Processes, kernel threads are keyed apart from user processes,
    // so a group is either all kernel threads or none and the kernel-thread
    // filter can judge it as a whole. Under Apps the key is the app id.
    using GroupKey = std::pair<QString, bool>;

    struct Group {
        GroupKey key;
        Section section = ProcessesSection;
        QVector<ProcessInfo> members; // ascending by pid
        // Whether the members are exposed as child rows. Kept apart from
        // members.size() because the diff passes through intermediate sizes
        // the view must not see: 3 -> 1 -> 3 is still a group throughout.
        bool hasChildren = false;
        int row = 0; // position in its section, for parent()

        QString appName;
        QString appIcon;
        int mainMember = 0; // index into members of the app's main process
        Totals totals;
    };

    struct SectionNode {
        // Ascending by key. Heap-allocated so that a child index can point
        // at its group and stay valid while groups move around it.
        std::vector<std::unique_ptr<Group>> groups;
    };

    // Index internal pointers: a section row has none, a group row points at
    // its SectionNode, a process row points at its Group.
    bool isSectionNode(const void *pointer) const;
    Section sectionOf(const void *node) const;
    // The group an index belongs to (itself, or the parent of a process
    // row); nullptr for a section row.
    Group *groupOf(const QModelIndex &index) const;

    QVariant sectionData(Section section, Column column, int role) const;
    QVariant processData(const ProcessInfo &p, Column column, int role) const;
    QVariant groupData(const Group &group, Column column, int role) const;

    void syncSection(Section section,
                     std::map<GroupKey, QVector<ProcessInfo>> &incoming);
    void syncMembers(Group &group, QVector<ProcessInfo> &incoming);
    void reindexGroups(Section section, int from);
    static void refreshGroup(Group &group);
    void emitAllChanged();

    std::array<SectionNode, SectionCount> m_sections;
    Totals m_totals;
    // ProcessSnapshot::memUsedBytes of the last snapshot; 0 when unknown.
    quint64 m_memUsedBytes = 0;
    int m_processCount = 0;
};

// Search and sort in front of ProcessModel. Kernel threads are hidden by
// default: on a desktop they are numerous, unkillable noise. Filtering is
// recursive, so a group is shown when any of its processes matches, and a
// section when anything in it does. Sections keep their order (Apps first)
// whichever way the view is sorted.
class ProcessFilterProxy : public QSortFilterProxyModel
{
    Q_OBJECT

public:
    explicit ProcessFilterProxy(QObject *parent = nullptr);

    void setSearchText(const QString &text);
    bool hasSearchText() const { return !m_searchText.isEmpty(); }
    void setShowKernelThreads(bool show);
    bool showKernelThreads() const { return m_showKernelThreads; }

protected:
    bool filterAcceptsRow(int sourceRow,
                          const QModelIndex &sourceParent) const override;
    bool lessThan(const QModelIndex &left, const QModelIndex &right) const override;

private:
    QString m_searchText;
    bool m_showKernelThreads = false;
};
