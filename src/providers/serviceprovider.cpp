#include "serviceprovider.h"

#include <QCoreApplication>
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QFileInfo>
#include <QSet>
#include <QVariantMap>

#include <algorithm>
#include <memory>

namespace {

constexpr char kService[] = "org.freedesktop.systemd1";
constexpr char kManagerPath[] = "/org/freedesktop/systemd1";
constexpr char kManagerInterface[] = "org.freedesktop.systemd1.Manager";
constexpr char kServiceInterface[] = "org.freedesktop.systemd1.Service";
constexpr char kPropertiesInterface[] = "org.freedesktop.DBus.Properties";

constexpr int kListTimeoutMsec = 5000;
// Long enough for someone to type a password into polkit's dialog.
constexpr int kActionTimeoutMsec = 5 * 60 * 1000;

QDBusConnection busFor(bool user)
{
    return user ? QDBusConnection::sessionBus() : QDBusConnection::systemBus();
}

// Whether systemd might have a cgroup with processes for a unit in this
// state; only those are worth a property fetch.
bool mayHaveProcesses(const QString &activeState)
{
    return activeState != QLatin1String("inactive") && activeState != QLatin1String("failed");
}

} // namespace

ServiceProvider::ServiceProvider(const QString &root, int cpuCount, QObject *parent)
    : QObject(parent)
    , m_root(root)
    , m_usage(root, cpuCount)
{
    m_system.user = false;
    m_system.connected = busFor(false).isConnected();
    m_system.failed = !m_system.connected;
    m_user.user = true;
    m_user.connected = busFor(true).isConnected();
    m_user.failed = !m_user.connected;
}

QString ServiceProvider::cacheKey(bool user, const QString &unit)
{
    return (user ? QLatin1String("u:") : QLatin1String("s:")) + unit;
}

void ServiceProvider::sample(int intervalMsec)
{
    emit sampled(snapshot(intervalMsec));
    requestList(m_system);
    requestList(m_user);
}

void ServiceProvider::requestList(Manager &manager)
{
    if (manager.failed || manager.pending) {
        return;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kService), QLatin1String(kManagerPath), QLatin1String(kManagerInterface),
        QStringLiteral("ListUnitsByPatterns"));
    call << QStringList() << QStringList{QStringLiteral("*.service")};
    manager.pending = true;
    auto *watcher = new QDBusPendingCallWatcher(
        busFor(manager.user).asyncCall(call, kListTimeoutMsec), this);
    Manager *target = &manager;
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, target](QDBusPendingCallWatcher *finished) { onList(*target, finished); });
}

void ServiceProvider::onList(Manager &manager, QDBusPendingCallWatcher *watcher)
{
    watcher->deleteLater();
    manager.pending = false;
    const QDBusMessage reply = watcher->reply();
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        // A manager that never answered is taken to be absent; one that has
        // answered before just keeps its last list until the next try.
        if (!manager.answered) {
            manager.failed = true;
            if (!m_emittedFirstList && (m_system.failed || m_system.answered)
                && (m_user.failed || m_user.answered)) {
                m_emittedFirstList = true;
                emit sampled(snapshot(0));
            }
        }
        return;
    }

    // a(ssssssouso): name, description, load, active, sub, following, path,
    // job id, job type, job path. Demarshalled by hand, as in SessionProvider.
    QVector<ServiceInfo> units;
    const QDBusArgument argument = reply.arguments().first().value<QDBusArgument>();
    argument.beginArray();
    while (!argument.atEnd()) {
        ServiceInfo unit;
        QString following;
        QDBusObjectPath path;
        uint jobId = 0;
        QString jobType;
        QDBusObjectPath jobPath;
        argument.beginStructure();
        argument >> unit.unit >> unit.description >> unit.loadState >> unit.activeState
            >> unit.subState >> following >> path >> jobId >> jobType >> jobPath;
        argument.endStructure();
        unit.objectPath = path.path();
        unit.user = manager.user;
        // Units systemd merely heard of (a Wants= on something not
        // installed) are noise in a list of services.
        if (unit.loadState == QLatin1String("not-found")) {
            continue;
        }
        units.append(unit);
    }
    argument.endArray();
    std::sort(units.begin(), units.end(),
              [](const ServiceInfo &a, const ServiceInfo &b) { return a.unit < b.unit; });

    manager.units = std::move(units);
    manager.answered = true;
    refreshDetails(manager);

    if (!m_emittedFirstList && (m_system.failed || m_system.answered)
        && (m_user.failed || m_user.answered)) {
        // Fill the view as soon as both managers have answered, rather than
        // a tick later.
        m_emittedFirstList = true;
        emit sampled(snapshot(0));
    }
}

bool ServiceProvider::processExists(uint pid) const
{
    return QFileInfo::exists(m_root + QStringLiteral("/proc/") + QString::number(pid));
}

void ServiceProvider::refreshDetails(Manager &manager)
{
    QSet<QString> seen;
    for (const ServiceInfo &unit : std::as_const(manager.units)) {
        const QString key = cacheKey(manager.user, unit.unit);
        seen.insert(key);
        Cached &cached = m_cache[key];
        // A changed state, or a main process that has gone (a restart
        // between two ticks leaves the state as it was), makes the cached
        // pid and cgroup stale.
        const bool changed = cached.activeState != unit.activeState
            || cached.subState != unit.subState
            || (cached.mainPid > 0 && !processExists(cached.mainPid));
        if (changed) {
            cached.activeState = unit.activeState;
            cached.subState = unit.subState;
            cached.mainPid = 0;
            cached.controlGroup.clear();
            cached.fetched = false;
        }
        if (!cached.fetched && !cached.pending && mayHaveProcesses(unit.activeState)) {
            requestDetails(manager.user, unit);
        }
    }
    // Forget units that left this manager's list.
    const QString prefix = cacheKey(manager.user, QString());
    for (auto it = m_cache.begin(); it != m_cache.end();) {
        if (it.key().startsWith(prefix) && !seen.contains(it.key())) {
            it = m_cache.erase(it);
        } else {
            ++it;
        }
    }
}

void ServiceProvider::requestDetails(bool user, const ServiceInfo &service)
{
    const QString key = cacheKey(user, service.unit);
    m_cache[key].pending = true;
    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kService), service.objectPath, QLatin1String(kPropertiesInterface),
        QStringLiteral("GetAll"));
    call << QLatin1String(kServiceInterface);
    auto *watcher =
        new QDBusPendingCallWatcher(busFor(user).asyncCall(call, kListTimeoutMsec), this);
    const QString state = service.activeState + QLatin1Char('/') + service.subState;
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, key, state](QDBusPendingCallWatcher *finished) {
                finished->deleteLater();
                const auto it = m_cache.find(key);
                if (it == m_cache.end()) {
                    return; // the unit left the list meanwhile
                }
                it->pending = false;
                // A reply for a state the unit has since left is stale.
                if (it->activeState + QLatin1Char('/') + it->subState != state) {
                    return;
                }
                const QDBusMessage reply = finished->reply();
                it->fetched = true;
                if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
                    return;
                }
                QVariantMap map;
                reply.arguments().first().value<QDBusArgument>() >> map;
                it->mainPid = map.value(QStringLiteral("MainPID")).toUInt();
                it->controlGroup = map.value(QStringLiteral("ControlGroup")).toString();
            });
}

ServiceSnapshot ServiceProvider::snapshot(int intervalMsec)
{
    ServiceSnapshot result;
    result.systemAvailable = m_system.answered;
    result.userAvailable = m_user.answered;
    result.listed = (m_system.answered || m_system.failed) && (m_user.answered || m_user.failed);
    result.services.reserve(m_system.units.size() + m_user.units.size());
    for (const Manager *manager : {&m_system, &m_user}) {
        for (ServiceInfo unit : manager->units) {
            const auto cached = m_cache.constFind(cacheKey(manager->user, unit.unit));
            if (cached != m_cache.constEnd() && cached->fetched
                && mayHaveProcesses(unit.activeState)) {
                unit.mainPid = cached->mainPid;
                unit.controlGroup = cached->controlGroup;
            }
            result.services.append(unit);
        }
    }
    m_usage.update(result.services, intervalMsec);
    return result;
}

void ServiceProvider::fetchProperties(
    const ServiceInfo &service, QObject *context,
    std::function<void(const QVariantMap &unit, const QVariantMap &service)> done)
{
    const auto getAll = [&service](const char *interface) {
        QDBusMessage call = QDBusMessage::createMethodCall(
            QLatin1String(kService), service.objectPath, QLatin1String(kPropertiesInterface),
            QStringLiteral("GetAll"));
        call << QLatin1String(interface);
        return busFor(service.user).asyncCall(call, kListTimeoutMsec);
    };
    const auto toMap = [](const QDBusMessage &reply) {
        QVariantMap map;
        if (reply.type() == QDBusMessage::ReplyMessage && !reply.arguments().isEmpty()) {
            reply.arguments().first().value<QDBusArgument>() >> map;
        }
        return map;
    };

    auto *unitWatcher = new QDBusPendingCallWatcher(getAll("org.freedesktop.systemd1.Unit"),
                                                    context);
    auto *serviceWatcher = new QDBusPendingCallWatcher(getAll(kServiceInterface), context);
    // Both replies are wanted together; the second to arrive delivers them.
    auto remaining = std::make_shared<int>(2);
    const auto finish = [=](QDBusPendingCallWatcher *) {
        if (--*remaining > 0) {
            return;
        }
        done(toMap(unitWatcher->reply()), toMap(serviceWatcher->reply()));
        unitWatcher->deleteLater();
        serviceWatcher->deleteLater();
    };
    QObject::connect(unitWatcher, &QDBusPendingCallWatcher::finished, context, finish);
    QObject::connect(serviceWatcher, &QDBusPendingCallWatcher::finished, context, finish);
}

void ServiceProvider::control(const ServiceInfo &service, Action action, QObject *context,
                              std::function<void(const QString &error)> done)
{
    QString method;
    switch (action) {
    case Action::Start:
        method = QStringLiteral("StartUnit");
        break;
    case Action::Stop:
        method = QStringLiteral("StopUnit");
        break;
    case Action::Restart:
        method = QStringLiteral("RestartUnit");
        break;
    }
    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kService), QLatin1String(kManagerPath), QLatin1String(kManagerInterface),
        method);
    call << service.unit << QStringLiteral("replace");
    // Lets systemd ask polkit, which shows its own authentication dialog,
    // instead of refusing a system unit outright.
    call.setInteractiveAuthorizationAllowed(true);

    auto *watcher = new QDBusPendingCallWatcher(
        busFor(service.user).asyncCall(call, kActionTimeoutMsec), context);
    QObject::connect(watcher, &QDBusPendingCallWatcher::finished, context,
                     [done](QDBusPendingCallWatcher *finished) {
                         finished->deleteLater();
                         const QDBusMessage reply = finished->reply();
                         if (reply.type() == QDBusMessage::ReplyMessage) {
                             done(QString());
                             return;
                         }
                         if (reply.errorName()
                             == QLatin1String("org.freedesktop.DBus.Error.AccessDenied")) {
                             done(QCoreApplication::translate("ServiceProvider",
                                                              "Not authorized."));
                             return;
                         }
                         done(reply.errorMessage().isEmpty() ? reply.errorName()
                                                             : reply.errorMessage());
                     });
}
