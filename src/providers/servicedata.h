#pragma once

#include <QHash>
#include <QString>
#include <QVector>

// The Services view's data, kept apart from the D-Bus code that fills it so
// the model and the cgroup maths stay QtCore-only and testable on fixtures.

struct ServiceInfo {
    QString unit;        // "NetworkManager.service"
    QString description;
    QString loadState;   // loaded, not-found, masked, error
    QString activeState; // active, inactive, failed, activating, deactivating, reloading
    QString subState;    // running, exited, dead, failed, ...
    bool user = false;   // from the user's own manager rather than the system one
    QString objectPath;
    // From the Service interface, fetched only when the unit changes state.
    // 0 / empty while unknown or not running.
    uint mainPid = 0;
    QString controlGroup;
    // From the unit's cgroup; negative while unknown (not running, no
    // previous reading yet, or the controller is not enabled there).
    double cpuPercent = -1.0;
    qint64 memoryBytes = -1;
};

struct ServiceSnapshot {
    QVector<ServiceInfo> services; // system first, then user, each by unit name
    // Whether each manager answered at all. Neither: the host has no systemd
    // (or no bus), and the view shows a hint instead of an empty list.
    bool systemAvailable = false;
    bool userAvailable = false;
    // False until the first list arrived, so "loading" is not shown as "none".
    bool listed = false;
};

namespace services {

// The filter buckets. "active (exited)" — a oneshot that ran and finished —
// counts as stopped: nothing of it is running, and listing it under Running
// would put a row with no process and no usage among the live ones.
enum class Category { Running, Failed, Stopped };
Category categoryOf(const QString &activeState, const QString &subState);

// systemctl's own wording: "active (running)", "failed (failed)" is shortened
// to "failed".
QString describeState(const QString &activeState, const QString &subState);

struct CgroupUsage {
    qint64 cpuUsageUsec = -1; // cpu.stat usage_usec
    qint64 memoryBytes = -1;  // memory.current
};

// `root` is prepended to /sys/fs/cgroup, as in the providers.
CgroupUsage readCgroupUsage(const QString &root, const QString &controlGroup);

// Turns cumulative cgroup CPU time into a share of total capacity (all CPUs,
// as for processes) over an interval passed in, not measured.
class UsageTracker
{
public:
    UsageTracker(const QString &root, int cpuCount);

    // Fills cpuPercent and memoryBytes for every service with a cgroup.
    void update(QVector<ServiceInfo> &services, int intervalMsec);

private:
    QString m_root;
    int m_cpuCount;
    // Keyed by cgroup path: a restarted service gets a fresh cgroup whose
    // counter starts again from zero, and a drop is treated as a first
    // reading rather than a negative rate.
    QHash<QString, qint64> m_previousUsec;
};

} // namespace services
