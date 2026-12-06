// ServiceModel tests: the two fixed sections, the per-section diff, totals
// and the state filter, all under QAbstractItemModelTester.

#include <QAbstractItemModelTester>
#include <QPersistentModelIndex>
#include <QTest>

#include "servicemodel.h"

namespace {

ServiceInfo service(const QString &unit, bool user = false,
                    const QString &active = QStringLiteral("active"),
                    const QString &sub = QStringLiteral("running"), double cpu = -1.0,
                    qint64 memory = -1)
{
    ServiceInfo s;
    s.unit = unit;
    s.description = unit + QStringLiteral(" daemon");
    s.loadState = QStringLiteral("loaded");
    s.activeState = active;
    s.subState = sub;
    s.user = user;
    s.cpuPercent = cpu;
    s.memoryBytes = memory;
    return s;
}

ServiceSnapshot snapshot(const QVector<ServiceInfo> &services)
{
    ServiceSnapshot s;
    s.services = services;
    s.systemAvailable = true;
    s.userAvailable = true;
    s.listed = true;
    return s;
}

QModelIndex systemSection(const QAbstractItemModel &model)
{
    return model.index(ServiceModel::SystemSection, 0);
}

QModelIndex userSection(const QAbstractItemModel &model)
{
    return model.index(ServiceModel::UserSection, 0);
}

} // namespace

class TestServiceModel : public QObject
{
    Q_OBJECT

private slots:
    void sectionsSplitByManager();
    void diffKeepsHeldIndexes();
    void totalsSkipUnmeasured();
    void totalsCountNestedCgroupsOnce();
    void categoriesFollowSystemdStates();
    void filterByCategoryAndSearch();
    void sectionsKeepTheirOrder();
};

void TestServiceModel::sectionsSplitByManager()
{
    ServiceModel model;
    QAbstractItemModelTester tester(&model);
    QCOMPARE(model.rowCount(), int(ServiceModel::SectionCount));

    model.setSnapshot(snapshot({service(QStringLiteral("sshd.service")),
                                service(QStringLiteral("pipewire.service"), true),
                                service(QStringLiteral("dbus.service"))}));
    QCOMPARE(model.rowCount(systemSection(model)), 2);
    QCOMPARE(model.rowCount(userSection(model)), 1);
    // Sorted by unit name within a section.
    QCOMPARE(model.index(0, ServiceModel::Name, systemSection(model)).data().toString(),
             QStringLiteral("dbus.service"));
    QCOMPARE(userSection(model).data().toString(), QStringLiteral("User services"));
    QVERIFY(!(model.flags(userSection(model)) & Qt::ItemIsSelectable));
    QCOMPARE(model.serviceCount(), 3);
    QCOMPARE(model.runningCount(), 3);
    QVERIFY(model.find(true, QStringLiteral("pipewire.service")));
    QVERIFY(!model.find(false, QStringLiteral("pipewire.service")));
}

void TestServiceModel::diffKeepsHeldIndexes()
{
    ServiceModel model;
    QAbstractItemModelTester tester(&model);
    model.setSnapshot(snapshot({service(QStringLiteral("b.service")),
                                service(QStringLiteral("d.service"))}));
    const QPersistentModelIndex held = model.index(1, ServiceModel::Name, systemSection(model));
    QCOMPARE(held.data().toString(), QStringLiteral("d.service"));

    // Units appear before and after it and one disappears: it keeps
    // pointing at the same unit, now with its new state.
    model.setSnapshot(snapshot({service(QStringLiteral("a.service")),
                                service(QStringLiteral("c.service")),
                                service(QStringLiteral("d.service"), false,
                                        QStringLiteral("failed"), QStringLiteral("failed")),
                                service(QStringLiteral("e.service"))}));
    QVERIFY(held.isValid());
    QCOMPARE(held.data().toString(), QStringLiteral("d.service"));
    QCOMPARE(held.row(), 2);
    QCOMPARE(QModelIndex(held).siblingAtColumn(ServiceModel::State).data().toString(),
             QStringLiteral("failed"));

    model.setSnapshot(snapshot({}));
    QCOMPARE(model.rowCount(systemSection(model)), 0);
}

void TestServiceModel::totalsSkipUnmeasured()
{
    ServiceInfo a = service(QStringLiteral("a.service"), false, QStringLiteral("active"),
                            QStringLiteral("running"), 1.5, 1024);
    a.controlGroup = QStringLiteral("/system.slice/a.service");
    ServiceModel model;
    model.setSnapshot(snapshot({a,
                                service(QStringLiteral("b.service"), false,
                                        QStringLiteral("inactive"), QStringLiteral("dead"))}));
    QCOMPARE(model.headerData(ServiceModel::Cpu, Qt::Horizontal, ServiceModel::TotalRole)
                 .toString(),
             QStringLiteral("1.5%"));
    const QModelIndex b = model.index(1, ServiceModel::Cpu, systemSection(model));
    QCOMPARE(b.data().toString(), QStringLiteral("—"));
    QCOMPARE(b.siblingAtColumn(ServiceModel::Pid).data().toString(), QString());

    model.setSnapshot(snapshot({service(QStringLiteral("b.service"), false,
                                        QStringLiteral("inactive"), QStringLiteral("dead"))}));
    QCOMPARE(model.headerData(ServiceModel::Memory, Qt::Horizontal, ServiceModel::TotalRole)
                 .toString(),
             QStringLiteral("—"));
}

void TestServiceModel::totalsCountNestedCgroupsOnce()
{
    ServiceInfo manager = service(QStringLiteral("user@1000.service"), false,
                                  QStringLiteral("active"), QStringLiteral("running"), 2.0, 1000);
    manager.controlGroup = QStringLiteral("/user.slice/user-1000.slice/user@1000.service");
    ServiceInfo inner = service(QStringLiteral("pipewire.service"), true,
                                QStringLiteral("active"), QStringLiteral("running"), 1.0, 300);
    inner.controlGroup = manager.controlGroup + QStringLiteral("/session.slice/pipewire.service");
    // A sibling whose path merely starts with the same characters is not
    // nested.
    ServiceInfo sibling = service(QStringLiteral("user@10000.service"), false,
                                  QStringLiteral("active"), QStringLiteral("running"), 0.5, 50);
    sibling.controlGroup = QStringLiteral("/user.slice/user-1000.slice/user@10000.service");

    ServiceModel model;
    model.setSnapshot(snapshot({manager, inner, sibling}));
    QCOMPARE(model.headerData(ServiceModel::Cpu, Qt::Horizontal, ServiceModel::TotalRole)
                 .toString(),
             QStringLiteral("2.5%"));
}

void TestServiceModel::categoriesFollowSystemdStates()
{
    using services::Category;
    QCOMPARE(services::categoryOf(QStringLiteral("active"), QStringLiteral("running")),
             Category::Running);
    // A oneshot that ran and finished is not running anything.
    QCOMPARE(services::categoryOf(QStringLiteral("active"), QStringLiteral("exited")),
             Category::Stopped);
    QCOMPARE(services::categoryOf(QStringLiteral("activating"), QStringLiteral("start")),
             Category::Running);
    QCOMPARE(services::categoryOf(QStringLiteral("failed"), QStringLiteral("failed")),
             Category::Failed);
    QCOMPARE(services::categoryOf(QStringLiteral("inactive"), QStringLiteral("dead")),
             Category::Stopped);
    QCOMPARE(services::describeState(QStringLiteral("active"), QStringLiteral("running")),
             QStringLiteral("active (running)"));
    QCOMPARE(services::describeState(QStringLiteral("failed"), QStringLiteral("failed")),
             QStringLiteral("failed"));
}

void TestServiceModel::filterByCategoryAndSearch()
{
    ServiceModel model;
    ServiceFilterProxy proxy;
    proxy.setSourceModel(&model);
    QAbstractItemModelTester tester(&proxy);
    model.setSnapshot(snapshot({service(QStringLiteral("sshd.service")),
                                service(QStringLiteral("broken.service"), false,
                                        QStringLiteral("failed"), QStringLiteral("failed")),
                                service(QStringLiteral("pipewire.service"), true)}));
    QCOMPARE(proxy.rowCount(), 2);

    // Failed only: the user section has none, so it is hidden.
    proxy.setCategory(int(services::Category::Failed));
    QCOMPARE(proxy.rowCount(), 1);
    QCOMPARE(proxy.rowCount(proxy.index(0, 0)), 1);
    QCOMPARE(proxy.index(0, 0, proxy.index(0, 0)).data().toString(),
             QStringLiteral("broken.service"));

    proxy.setCategory(-1);
    // Description is searched too; section titles never match.
    proxy.setSearchText(QStringLiteral("pipewire.service daemon"));
    QCOMPARE(proxy.rowCount(), 1);
    proxy.setSearchText(QStringLiteral("services"));
    QCOMPARE(proxy.rowCount(), 0);
}

void TestServiceModel::sectionsKeepTheirOrder()
{
    ServiceModel model;
    ServiceFilterProxy proxy;
    proxy.setSourceModel(&model);
    model.setSnapshot(snapshot({service(QStringLiteral("a.service")),
                                service(QStringLiteral("z.service"), true)}));
    for (const Qt::SortOrder order : {Qt::AscendingOrder, Qt::DescendingOrder}) {
        proxy.sort(ServiceModel::Name, order);
        QCOMPARE(proxy.index(0, 0).data().toString(), QStringLiteral("System services"));
    }
}

QTEST_MAIN(TestServiceModel)
#include "tst_servicemodel.moc"
