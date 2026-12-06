#include "servicedata.h"

#include <QFile>

namespace services {

namespace {

QByteArray readSmall(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.read(16 * 1024);
}

} // namespace

Category categoryOf(const QString &activeState, const QString &subState)
{
    if (activeState == QLatin1String("failed")) {
        return Category::Failed;
    }
    if (activeState == QLatin1String("active")) {
        return subState == QLatin1String("exited") ? Category::Stopped : Category::Running;
    }
    if (activeState == QLatin1String("activating") || activeState == QLatin1String("deactivating")
        || activeState == QLatin1String("reloading") || activeState == QLatin1String("refreshing")) {
        return Category::Running;
    }
    return Category::Stopped;
}

QString describeState(const QString &activeState, const QString &subState)
{
    if (subState.isEmpty() || subState == activeState) {
        return activeState;
    }
    return QStringLiteral("%1 (%2)").arg(activeState, subState);
}

CgroupUsage readCgroupUsage(const QString &root, const QString &controlGroup)
{
    CgroupUsage usage;
    if (controlGroup.isEmpty()) {
        return usage;
    }
    const QString base = root + QStringLiteral("/sys/fs/cgroup") + controlGroup;

    for (const QByteArray &line : readSmall(base + QStringLiteral("/cpu.stat")).split('\n')) {
        if (line.startsWith("usage_usec ")) {
            bool ok = false;
            const qint64 value = line.mid(11).trimmed().toLongLong(&ok);
            if (ok) {
                usage.cpuUsageUsec = value;
            }
            break;
        }
    }

    // Absent where the memory controller is not enabled for the subtree.
    const QByteArray memory = readSmall(base + QStringLiteral("/memory.current")).trimmed();
    bool ok = false;
    const qint64 bytes = memory.toLongLong(&ok);
    if (ok) {
        usage.memoryBytes = bytes;
    }
    return usage;
}

UsageTracker::UsageTracker(const QString &root, int cpuCount)
    : m_root(root)
    , m_cpuCount(qMax(1, cpuCount))
{
}

void UsageTracker::update(QVector<ServiceInfo> &services, int intervalMsec)
{
    QHash<QString, qint64> current;
    for (ServiceInfo &service : services) {
        service.cpuPercent = -1.0;
        service.memoryBytes = -1;
        if (service.controlGroup.isEmpty()) {
            continue;
        }
        const CgroupUsage usage = readCgroupUsage(m_root, service.controlGroup);
        service.memoryBytes = usage.memoryBytes;
        if (usage.cpuUsageUsec < 0) {
            continue;
        }
        current.insert(service.controlGroup, usage.cpuUsageUsec);
        const auto previous = m_previousUsec.constFind(service.controlGroup);
        if (previous == m_previousUsec.constEnd() || *previous > usage.cpuUsageUsec
            || intervalMsec <= 0) {
            continue; // first reading, or a fresh cgroup after a restart
        }
        const double capacityUsec = double(intervalMsec) * 1000.0 * m_cpuCount;
        service.cpuPercent =
            qMin(100.0, double(usage.cpuUsageUsec - *previous) / capacityUsec * 100.0);
    }
    // Only cgroups seen this time are kept, so the map cannot grow without
    // bound as services come and go.
    m_previousUsec = std::move(current);
}

} // namespace services
