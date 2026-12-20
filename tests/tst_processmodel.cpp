// ProcessModel tests: the Apps/Processes sections, grouping by app and by
// name, the totals, and the diff that keeps expanded groups and selections
// alive across ticks.
//
// Every test runs under QAbstractItemModelTester, which checks the model's
// structural invariants (parent/index round trips, row counts announced by
// begin/end signals) after every change. The diff is where a mistake would
// otherwise only show up as a crash in the view.

#include <QAbstractItemModelTester>
#include <QPersistentModelIndex>
#include <QTest>

#include "processmodel.h"

namespace {

ProcessInfo process(int pid, const QString &name, double cpu = 0.0,
                    quint64 rss = 0, uint uid = 1000)
{
    ProcessInfo p;
    p.pid = pid;
    p.name = name;
    p.command = name;
    p.uid = uid;
    p.user = uid == 0 ? QStringLiteral("root") : QStringLiteral("user");
    p.cpuPercent = cpu;
    p.rssBytes = rss;
    p.threads = 1;
    p.state = QLatin1Char('S');
    return p;
}

ProcessSnapshot snapshot(QVector<ProcessInfo> processes)
{
    std::sort(processes.begin(), processes.end(),
              [](const ProcessInfo &a, const ProcessInfo &b) { return a.pid < b.pid; });
    ProcessSnapshot s;
    s.processes = processes;
    return s;
}

ProcessInfo appProcess(int pid, const QString &name, const QString &appId,
                       bool root = false, quint64 startTicks = 0)
{
    ProcessInfo p = process(pid, name);
    p.appId = appId;
    p.appName = appId + QStringLiteral(" App");
    p.appIcon = appId;
    p.isAppRoot = root;
    p.startTicks = startTicks;
    return p;
}

QModelIndex sectionIndex(const QAbstractItemModel &model, ProcessModel::Section section)
{
    return model.index(int(section), 0);
}

QModelIndex processesSection(const QAbstractItemModel &model)
{
    return sectionIndex(model, ProcessModel::ProcessesSection);
}

QModelIndex appsSection(const QAbstractItemModel &model)
{
    return sectionIndex(model, ProcessModel::AppsSection);
}

// Row for a name under a parent, found by scanning; -1 if absent.
int rowOf(const QAbstractItemModel &model, const QModelIndex &parent, const QString &name)
{
    for (int row = 0; row < model.rowCount(parent); ++row) {
        if (model.index(row, ProcessModel::Name, parent).data(ProcessModel::SortRole)
            == name.toLower()) {
            return row;
        }
    }
    return -1;
}

int rowOf(const QAbstractItemModel &model, const QString &name)
{
    return rowOf(model, processesSection(model), name);
}

QModelIndex groupIndex(const QAbstractItemModel &model, const QString &name, int column = 0)
{
    return model.index(rowOf(model, name), column, processesSection(model));
}

} // namespace

class TestProcessModel : public QObject
{
    Q_OBJECT

private slots:
    void groupsBySharedName();
    void singleProcessIsNotAGroup();
    void unmeasuredMembersAreLeftOutOfTotals();
    void kernelThreadsGroupApart();
    void groupsGrowAndShrink();
    void childIndexSurvivesGroupsMovingAroundIt();
    void searchByPidShowsItsGroup();
    void groupWithEveryPidReplaced();
    void sectionsAlwaysExist();
    void appsGroupByIdentity();
    void processMovesIntoAnAppWhenIdentified();
    void sectionsKeepTheirOrderInBothSortOrders();
    void headerTotalsRespectUnknownValues();
    void memoryHeadingIsTheSystemReading();
};

void TestProcessModel::groupsBySharedName()
{
    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({
        process(10, QStringLiteral("firefox"), 2.0, 100),
        process(11, QStringLiteral("firefox"), 3.0, 200),
        process(12, QStringLiteral("firefox"), 0.5, 50),
        process(20, QStringLiteral("foot"), 1.0, 10),
    }));

    QCOMPARE(model.rowCount(processesSection(model)), 2);
    const QModelIndex group = groupIndex(model, QStringLiteral("firefox"));
    QCOMPARE(model.rowCount(group), 3);

    // The group row carries totals and no PID of its own...
    QCOMPARE(group.data(ProcessModel::PidRole).toInt(), 0);
    QCOMPARE(group.siblingAtColumn(ProcessModel::Pid).data().toString(), QString());
    QCOMPARE(group.siblingAtColumn(ProcessModel::Cpu).data(ProcessModel::SortRole).toDouble(), 5.5);
    QCOMPARE(group.siblingAtColumn(ProcessModel::Memory).data(ProcessModel::SortRole).toULongLong(),
             quint64(350));
    QCOMPARE(group.siblingAtColumn(ProcessModel::Threads).data().toInt(), 3);

    // ...and the PIDs live only on the children.
    QCOMPARE(model.index(0, ProcessModel::Pid, group).data().toInt(), 10);
    QCOMPARE(model.index(2, ProcessModel::Pid, group).data(ProcessModel::PidRole).toInt(), 12);
}

void TestProcessModel::singleProcessIsNotAGroup()
{
    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({process(20, QStringLiteral("foot"), 1.0, 10)}));

    const QModelIndex row = model.index(0, 0, processesSection(model));
    QCOMPARE(model.rowCount(row), 0);
    QCOMPARE(row.data(ProcessModel::RowKindRole).toInt(), int(ProcessModel::ProcessRow));
    QCOMPARE(row.data().toString(), QStringLiteral("foot"));
    QCOMPARE(row.data(ProcessModel::PidRole).toInt(), 20);
}

void TestProcessModel::unmeasuredMembersAreLeftOutOfTotals()
{
    ProcessInfo measured = process(1, QStringLiteral("app"));
    measured.gpuComputePercent = 12.0;
    measured.ioAccessible = true;
    measured.diskReadBytesPerSec = 4096;
    ProcessInfo unmeasured = process(2, QStringLiteral("app"));
    unmeasured.diskReadBytesPerSec = 999; // unreadable, so must not count
    ProcessInfo alsoUnmeasured = process(3, QStringLiteral("other"));
    ProcessInfo alsoUnmeasured2 = process(4, QStringLiteral("other"));

    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({measured, unmeasured, alsoUnmeasured, alsoUnmeasured2}));

    const QModelIndex app = groupIndex(model, QStringLiteral("app"));
    QCOMPARE(app.siblingAtColumn(ProcessModel::GpuCompute).data(ProcessModel::SortRole).toDouble(), 12.0);
    QCOMPARE(app.siblingAtColumn(ProcessModel::DiskRead).data(ProcessModel::SortRole).toULongLong(),
             quint64(4096));

    // No member measured: the total is unknown, not zero.
    const QModelIndex other = groupIndex(model, QStringLiteral("other"));
    QCOMPARE(other.siblingAtColumn(ProcessModel::GpuCompute).data().toString(), QStringLiteral("—"));
    QCOMPARE(other.siblingAtColumn(ProcessModel::DiskRead).data().toString(), QStringLiteral("—"));
}

void TestProcessModel::kernelThreadsGroupApart()
{
    ProcessInfo kthread = process(2, QStringLiteral("worker"), 0.0, 0, 0);
    kthread.isKernelThread = true;

    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({kthread, process(50, QStringLiteral("worker"))}));

    QCOMPARE(model.rowCount(processesSection(model)), 2);
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    // Only the Processes section survives; Apps is empty and hidden.
    QCOMPARE(proxy.rowCount(), 1);
    const QModelIndex section = proxy.index(0, 0);
    QCOMPARE(proxy.rowCount(section), 1);
    QCOMPARE(proxy.index(0, 0, section).data(ProcessModel::PidRole).toInt(), 50);
}

void TestProcessModel::groupsGrowAndShrink()
{
    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    const QString name = QStringLiteral("bash");

    model.setSnapshot(snapshot({process(5, name)}));
    QCOMPARE(model.rowCount(model.index(0, 0, processesSection(model))), 0);

    model.setSnapshot(snapshot({process(5, name), process(9, name)}));
    QCOMPARE(model.rowCount(model.index(0, 0, processesSection(model))), 2);

    // Churn inside a group: 5 exits, 7 and 11 arrive.
    model.setSnapshot(snapshot({process(7, name), process(9, name), process(11, name)}));
    const QModelIndex group = model.index(0, 0, processesSection(model));
    QCOMPARE(model.rowCount(group), 3);
    QCOMPARE(model.index(0, ProcessModel::Pid, group).data().toInt(), 7);
    QCOMPARE(model.index(2, ProcessModel::Pid, group).data().toInt(), 11);

    // Down to one member, which also changes which process it is.
    model.setSnapshot(snapshot({process(11, name)}));
    QCOMPARE(model.rowCount(model.index(0, 0, processesSection(model))), 0);
    QCOMPARE(model.index(0, 0, processesSection(model)).data(ProcessModel::PidRole).toInt(), 11);

    model.setSnapshot(snapshot({}));
    QCOMPARE(model.rowCount(processesSection(model)), 0);
    QCOMPARE(model.rowCount(), int(ProcessModel::SectionCount));
}

void TestProcessModel::childIndexSurvivesGroupsMovingAroundIt()
{
    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({
        process(30, QStringLiteral("m")),
        process(40, QStringLiteral("z")),
        process(41, QStringLiteral("z")),
    }));

    const QModelIndex zGroup = groupIndex(model, QStringLiteral("z"));
    const QPersistentModelIndex child = model.index(1, ProcessModel::Pid, zGroup);
    QCOMPARE(child.data().toInt(), 41);

    // A group appears before z and another before that disappears, so z's
    // row moves twice while the child index is held.
    model.setSnapshot(snapshot({
        process(10, QStringLiteral("a")),
        process(11, QStringLiteral("b")),
        process(40, QStringLiteral("z")),
        process(41, QStringLiteral("z")),
    }));

    QVERIFY(child.isValid());
    QCOMPARE(child.data().toInt(), 41);
    QCOMPARE(child.parent().row(), rowOf(model, QStringLiteral("z")));
    QCOMPARE(child.parent().row(), 2);
}

void TestProcessModel::searchByPidShowsItsGroup()
{
    ProcessModel model;
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    QAbstractItemModelTester tester(&proxy);
    model.setSnapshot(snapshot({
        process(100, QStringLiteral("chromium")),
        process(1234, QStringLiteral("chromium")),
        process(300, QStringLiteral("foot")),
    }));

    proxy.setSearchText(QStringLiteral("1234"));
    QCOMPARE(proxy.rowCount(), 1);
    const QModelIndex section = proxy.index(0, 0);
    QCOMPARE(proxy.rowCount(section), 1);
    const QModelIndex group = proxy.index(0, 0, section);
    QCOMPARE(proxy.rowCount(group), 1);
    QCOMPARE(proxy.index(0, 0, group).data(ProcessModel::PidRole).toInt(), 1234);

    // Matching the name shows the whole group, and the member count in the
    // displayed name is not searchable text.
    proxy.setSearchText(QStringLiteral("chrom"));
    QCOMPARE(proxy.rowCount(proxy.index(0, 0, proxy.index(0, 0))), 2);
    proxy.setSearchText(QStringLiteral("(2)"));
    QCOMPARE(proxy.rowCount(), 0);
}

void TestProcessModel::groupWithEveryPidReplaced()
{
    // nvidia-smi is re-spawned every tick, so its group keeps its name while
    // no pid survives. Mid-diff the group is briefly empty, and the recursive
    // proxy re-filters it right then — this crashed the app on start.
    ProcessModel model;
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    QAbstractItemModelTester tester(&proxy);
    const QString name = QStringLiteral("nvidia-smi");

    model.setSnapshot(snapshot({process(100, name), process(101, name)}));
    model.setSnapshot(snapshot({process(200, name), process(201, name)}));

    QCOMPARE(proxy.rowCount(), 1);
    const QModelIndex group = proxy.index(0, 0, proxy.index(0, 0));
    QCOMPARE(proxy.rowCount(group), 2);
    QCOMPARE(proxy.index(0, 0, group).data(ProcessModel::PidRole).toInt(), 200);
}

void TestProcessModel::sectionsAlwaysExist()
{
    ProcessModel model;
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    QAbstractItemModelTester tester(&proxy);

    // Both section rows exist in the model from the start, so the view never
    // has to re-create them, but an empty one is not shown.
    QCOMPARE(model.rowCount(), int(ProcessModel::SectionCount));
    QCOMPARE(appsSection(model).data().toString(), QStringLiteral("Apps"));
    QCOMPARE(appsSection(model).data(ProcessModel::RowKindRole).toInt(),
             int(ProcessModel::SectionRow));
    QCOMPARE(proxy.rowCount(), 0);

    model.setSnapshot(snapshot({process(5, QStringLiteral("bash"))}));
    QCOMPARE(proxy.rowCount(), 1);

    // Searching for a section's own title matches nothing.
    proxy.setSearchText(QStringLiteral("processes"));
    QCOMPARE(proxy.rowCount(), 0);
}

void TestProcessModel::appsGroupByIdentity()
{
    ProcessModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({
        appProcess(100, QStringLiteral("vesktop"), QStringLiteral("vesktop"), true, 50),
        appProcess(101, QStringLiteral("vesktop"), QStringLiteral("vesktop")),
        appProcess(102, QStringLiteral("zygote"), QStringLiteral("vesktop")),
        appProcess(300, QStringLiteral("foot"), QStringLiteral("foot"), true),
        process(400, QStringLiteral("bash")),
    }));

    QCOMPARE(model.appCount(), 2);
    QCOMPARE(model.processCount(), 5);
    QCOMPARE(model.rowCount(appsSection(model)), 2);
    QCOMPARE(model.rowCount(processesSection(model)), 1);

    // Different process names, one app; named and iconed by its entry.
    const QModelIndex vesktop = model.index(rowOf(model, appsSection(model), QStringLiteral("vesktop App")),
                                            0, appsSection(model));
    QCOMPARE(vesktop.data().toString(), QStringLiteral("vesktop App"));
    QCOMPARE(vesktop.data(ProcessModel::RowKindRole).toInt(), int(ProcessModel::AppRow));
    QCOMPARE(vesktop.data(ProcessModel::IconNameRole).toString(), QStringLiteral("vesktop"));
    QCOMPARE(model.rowCount(vesktop), 3);
    // An app row is stopped through its main process.
    QCOMPARE(vesktop.data(ProcessModel::PidRole).toInt(), 100);
    QCOMPARE(vesktop.data(ProcessModel::StartTicksRole).toULongLong(), quint64(50));
    QCOMPARE(model.index(2, 0, vesktop).data(ProcessModel::AppIdRole).toString(),
             QStringLiteral("vesktop"));

    // A single-process app is still an app row, with its PID.
    const QModelIndex foot = model.index(rowOf(model, appsSection(model), QStringLiteral("foot App")),
                                         0, appsSection(model));
    QCOMPARE(model.rowCount(foot), 0);
    QCOMPARE(foot.data().toString(), QStringLiteral("foot App"));
    QCOMPARE(foot.data(ProcessModel::RowKindRole).toInt(), int(ProcessModel::AppRow));
    QCOMPARE(foot.siblingAtColumn(ProcessModel::Pid).data().toInt(), 300);
}

void TestProcessModel::processMovesIntoAnAppWhenIdentified()
{
    ProcessModel model;
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    QAbstractItemModelTester tester(&proxy);

    // Identity is re-read over a process's first samples, so a process can
    // start under Processes and move to Apps.
    model.setSnapshot(snapshot({process(10, QStringLiteral("firefox")),
                                process(11, QStringLiteral("firefox"))}));
    QCOMPARE(model.rowCount(processesSection(model)), 1);
    model.setSnapshot(snapshot({appProcess(10, QStringLiteral("firefox"), QStringLiteral("firefox"), true),
                                process(11, QStringLiteral("firefox"))}));
    QCOMPARE(model.rowCount(appsSection(model)), 1);
    QCOMPARE(model.rowCount(processesSection(model)), 1);
    QCOMPARE(model.index(0, 0, processesSection(model)).data(ProcessModel::PidRole).toInt(), 11);
    QCOMPARE(proxy.rowCount(), 2);
}

void TestProcessModel::sectionsKeepTheirOrderInBothSortOrders()
{
    ProcessModel model;
    ProcessFilterProxy proxy;
    proxy.setSourceModel(&model);
    model.setSnapshot(snapshot({appProcess(10, QStringLiteral("a"), QStringLiteral("a"), true),
                                process(20, QStringLiteral("z"))}));

    for (const Qt::SortOrder order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        proxy.sort(ProcessModel::Name, order);
        QCOMPARE(proxy.index(0, 0).data(ProcessModel::SortRole).toString(), QStringLiteral("Apps"));
        QCOMPARE(proxy.index(1, 0).data(ProcessModel::SortRole).toString(),
                 QStringLiteral("Processes"));
    }
}

void TestProcessModel::headerTotalsRespectUnknownValues()
{
    ProcessInfo measured = process(1, QStringLiteral("a"), 2.5, 1024);
    measured.gpuMemoryBytes = 4096;
    measured.sharedBytes = 512;
    ProcessInfo unmeasured = process(2, QStringLiteral("b"), 1.5, 1024);
    unmeasured.sharedBytes = 512;

    ProcessModel model;
    model.setSnapshot(snapshot({measured, unmeasured}));
    QCOMPARE(model.totals().cpuPercent, 4.0);
    QCOMPARE(model.totals().sharedBytes, quint64(1024));
    QCOMPARE(model.totals().gpuMemoryBytes, qint64(4096));
    QCOMPARE(model.headerData(ProcessModel::Cpu, Qt::Horizontal, ProcessModel::TotalRole)
                 .toString(),
             QStringLiteral("4.0%"));
    // Nobody's I/O was readable: the Disk total is unknown, not 0 B/s.
    QCOMPARE(model.headerData(ProcessModel::Disk, Qt::Horizontal, ProcessModel::TotalRole)
                 .toString(),
             QStringLiteral("—"));
    QCOMPARE(model.headerData(ProcessModel::Name, Qt::Horizontal, ProcessModel::TotalRole)
                 .toString(),
             QString());
}

void TestProcessModel::memoryHeadingIsTheSystemReading()
{
    // Two processes of 1 GiB resident each, most of it the same shared
    // pages: their sum says 2 GiB while the system has 1.5 GiB in use. The
    // heading states what the Performance view states, to the same decimal.
    const quint64 gibibyte = 1073741824ull;
    ProcessSnapshot shot =
        snapshot({process(1, QStringLiteral("a"), 0.0, gibibyte),
                  process(2, QStringLiteral("b"), 0.0, gibibyte)});
    shot.memUsedBytes = gibibyte + gibibyte / 2;

    ProcessModel model;
    model.setSnapshot(shot);
    QCOMPARE(model.totals().rssBytes, 2 * gibibyte);
    QCOMPARE(model.headerData(ProcessModel::Memory, Qt::Horizontal, ProcessModel::TotalRole)
                 .toString(),
             QStringLiteral("1.5 GiB"));

    // With no system reading the sum over the processes is all there is.
    shot.memUsedBytes = 0;
    model.setSnapshot(shot);
    QCOMPARE(model.headerData(ProcessModel::Memory, Qt::Horizontal, ProcessModel::TotalRole)
                 .toString(),
             QStringLiteral("2.0 GiB"));
}

QTEST_MAIN(TestProcessModel)
#include "tst_processmodel.moc"
