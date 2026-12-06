#pragma once

#include <QHash>
#include <QObject>
#include <QVariantMap>

#include <functional>

#include "servicedata.h"

class QDBusPendingCallWatcher;

// systemd services from both managers — the system one on the system bus and
// the user's own on the session bus — over D-Bus, with per-service CPU and
// memory read from each unit's cgroup (readable without privileges).
//
// Every D-Bus call is asynchronous: a unit list per manager on each tick, and
// a property fetch per unit only when its state changes. The tick itself
// only reads cgroup files and reports the latest list it has, so a slow bus
// never stalls the window.
//
// systemd is optional: a manager that does not answer is marked unavailable
// and not asked again.
class ServiceProvider : public QObject
{
    Q_OBJECT

public:
    enum class Action { Start, Stop, Restart };

    // `root` is prepended to /sys/fs/cgroup and /proc, as in the providers.
    ServiceProvider(const QString &root, int cpuCount, QObject *parent = nullptr);

    // Reports the newest list with fresh usage, and asks both managers for
    // the next one.
    void sample(int intervalMsec);

    // Start, stop or restart a unit through its manager. Polkit asks for
    // authorization itself where a system unit needs it. `done` receives an
    // empty string on success, or a message.
    static void control(const ServiceInfo &service, Action action, QObject *context,
                        std::function<void(const QString &error)> done);

    // The Unit and Service interfaces' properties of one unit, for its
    // details. Either map is empty if it could not be read.
    static void fetchProperties(const ServiceInfo &service, QObject *context,
                                std::function<void(const QVariantMap &unit,
                                                   const QVariantMap &service)> done);

signals:
    void sampled(const ServiceSnapshot &snapshot);

private:
    struct Manager {
        bool user = false;
        bool connected = false; // the bus itself exists
        bool answered = false;  // at least one list arrived
        bool failed = false;    // never answered: stop asking
        bool pending = false;
        QVector<ServiceInfo> units; // by unit name
    };

    struct Cached {
        QString activeState;
        QString subState;
        uint mainPid = 0;
        QString controlGroup;
        bool fetched = false;
        bool pending = false;
    };

    void requestList(Manager &manager);
    void onList(Manager &manager, QDBusPendingCallWatcher *watcher);
    void refreshDetails(Manager &manager);
    void requestDetails(bool user, const ServiceInfo &service);
    bool processExists(uint pid) const;
    ServiceSnapshot snapshot(int intervalMsec);
    static QString cacheKey(bool user, const QString &unit);

    QString m_root;
    services::UsageTracker m_usage;
    Manager m_system;
    Manager m_user;
    QHash<QString, Cached> m_cache;
    bool m_emittedFirstList = false;
};
