#include "upowerbatteries.h"

#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>

#include <algorithm>

namespace {

constexpr char kService[] = "org.freedesktop.UPower";
constexpr char kPath[] = "/org/freedesktop/UPower";
constexpr char kInterface[] = "org.freedesktop.UPower";
constexpr char kDeviceInterface[] = "org.freedesktop.UPower.Device";
constexpr int kTimeoutMsec = 3000;

// org.freedesktop.UPower.Device enums.
constexpr uint kTypeUnknown = 0;
constexpr uint kTypeLinePower = 1;
constexpr uint kTypeBattery = 2;

QString levelName(uint level)
{
    switch (level) {
    case 3: return QStringLiteral("Low");
    case 4: return QStringLiteral("Critical");
    case 6: return QStringLiteral("Normal");
    case 7: return QStringLiteral("High");
    case 8: return QStringLiteral("Full");
    default: return {};
    }
}

QString technologyName(uint technology)
{
    switch (technology) {
    case 1: return QStringLiteral("Li-ion");
    case 2: return QStringLiteral("Li-poly");
    case 3: return QStringLiteral("LiFePO4");
    case 4: return QStringLiteral("Lead acid");
    case 5: return QStringLiteral("NiCd");
    case 6: return QStringLiteral("NiMH");
    default: return {};
    }
}

// UPower reports 0 for "not known" in its energy and rate fields.
double positiveOrUnknown(const QVariant &value)
{
    const double number = value.toDouble();
    return number > 0.0 ? number : -1.0;
}

} // namespace

UpowerBatteries::UpowerBatteries(QObject *parent)
    : QObject(parent)
{
    QDBusConnection bus = QDBusConnection::systemBus();
    m_failed = !bus.isConnected();
    if (m_failed) {
        return;
    }
    bus.connect(QLatin1String(kService), QLatin1String(kPath), QLatin1String(kInterface),
                QStringLiteral("DeviceAdded"), this, SLOT(onDeviceAdded(QDBusObjectPath)));
    bus.connect(QLatin1String(kService), QLatin1String(kPath), QLatin1String(kInterface),
                QStringLiteral("DeviceRemoved"), this,
                SLOT(onDeviceRemoved(QDBusObjectPath)));
}

QVector<BatterySnapshot> UpowerBatteries::sample(const QStringList &sysfsNames)
{
    QVector<BatterySnapshot> batteries;
    if (m_failed) {
        return batteries;
    }
    if (!m_enumerated) {
        enumerate();
        return batteries;
    }
    for (auto it = m_devices.cbegin(); it != m_devices.cend(); ++it) {
        const QString nativePath = it->properties.value(QStringLiteral("NativePath")).toString();
        if (sysfsNames.contains(nativePath)) {
            continue;
        }
        BatterySnapshot battery;
        if (toSnapshot(it.key(), it->properties, &battery)) {
            batteries.append(battery);
        }
    }
    // Object paths sort as the devices were added, which keeps "Battery N"
    // numbering steady.
    std::sort(batteries.begin(), batteries.end(),
              [](const BatterySnapshot &a, const BatterySnapshot &b) { return a.id < b.id; });

    for (auto it = m_devices.cbegin(); it != m_devices.cend(); ++it) {
        requestProperties(it.key());
    }
    return batteries;
}

void UpowerBatteries::enumerate()
{
    if (m_enumerating) {
        return;
    }
    m_enumerating = true;
    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kService), QLatin1String(kPath), QLatin1String(kInterface),
        QStringLiteral("EnumerateDevices"));
    // Use UPower if it runs; never start it just for this.
    call.setAutoStartService(false);
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(call, kTimeoutMsec), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this](QDBusPendingCallWatcher *finished) {
                finished->deleteLater();
                m_enumerating = false;
                const QDBusPendingReply<QList<QDBusObjectPath>> reply = *finished;
                if (reply.isError()) {
                    // No daemon (or one that will not talk): stop asking.
                    m_failed = true;
                    return;
                }
                m_enumerated = true;
                for (const QDBusObjectPath &path : reply.value()) {
                    onDeviceAdded(path);
                }
            });
}

void UpowerBatteries::onDeviceAdded(const QDBusObjectPath &path)
{
    if (m_failed || m_devices.contains(path.path())) {
        return;
    }
    m_devices.insert(path.path(), Device());
    requestProperties(path.path());
}

void UpowerBatteries::onDeviceRemoved(const QDBusObjectPath &path)
{
    m_devices.remove(path.path());
}

void UpowerBatteries::requestProperties(const QString &path)
{
    auto it = m_devices.find(path);
    if (it == m_devices.end() || it->pending) {
        return;
    }
    it->pending = true;
    QDBusMessage call = QDBusMessage::createMethodCall(
        QLatin1String(kService), path, QStringLiteral("org.freedesktop.DBus.Properties"),
        QStringLiteral("GetAll"));
    call << QLatin1String(kDeviceInterface);
    call.setAutoStartService(false);
    auto *watcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(call, kTimeoutMsec), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, path](QDBusPendingCallWatcher *finished) {
                finished->deleteLater();
                const QDBusPendingReply<QVariantMap> reply = *finished;
                auto device = m_devices.find(path);
                if (device == m_devices.end()) {
                    return; // removed while the call was out
                }
                device->pending = false;
                if (!reply.isError()) {
                    device->properties = reply.value();
                }
            });
}

bool UpowerBatteries::toSnapshot(const QString &path, const QVariantMap &properties,
                                 BatterySnapshot *battery)
{
    if (properties.isEmpty()) {
        return false; // not read yet
    }
    const uint type = properties.value(QStringLiteral("Type")).toUInt();
    if (type == kTypeUnknown || type == kTypeLinePower
        || !properties.value(QStringLiteral("IsPresent")).toBool()) {
        return false;
    }

    battery->id = QStringLiteral("upower:") + path;
    battery->name = properties.value(QStringLiteral("Model")).toString();
    if (battery->name.isEmpty()) {
        battery->name = properties.value(QStringLiteral("NativePath")).toString();
    }
    battery->manufacturer = properties.value(QStringLiteral("Vendor")).toString();
    battery->serial = properties.value(QStringLiteral("Serial")).toString();
    battery->technology = technologyName(properties.value(QStringLiteral("Technology")).toUInt());
    battery->system = type == kTypeBattery
        && properties.value(QStringLiteral("PowerSupply")).toBool();

    switch (properties.value(QStringLiteral("State")).toUInt()) {
    case 1: battery->state = BatterySnapshot::State::Charging; break;
    case 2:
    case 6: battery->state = BatterySnapshot::State::Discharging; break;
    case 4: battery->state = BatterySnapshot::State::Full; break;
    case 5: battery->state = BatterySnapshot::State::NotCharging; break;
    default: battery->state = BatterySnapshot::State::Unknown; break;
    }

    // Level 1 is "none": the device reports a real percentage. Any other
    // level means the percentage is only UPower's guess from that level.
    const uint level = properties.value(QStringLiteral("BatteryLevel")).toUInt();
    if (level <= 1) {
        battery->percent = qBound(0.0, properties.value(QStringLiteral("Percentage")).toDouble(),
                                  100.0);
    } else {
        battery->capacityLevel = levelName(level);
    }

    battery->energyNowWh = positiveOrUnknown(properties.value(QStringLiteral("Energy")));
    battery->energyFullWh = positiveOrUnknown(properties.value(QStringLiteral("EnergyFull")));
    battery->energyFullDesignWh =
        positiveOrUnknown(properties.value(QStringLiteral("EnergyFullDesign")));
    battery->powerW = positiveOrUnknown(properties.value(QStringLiteral("EnergyRate")));
    battery->voltageV = positiveOrUnknown(properties.value(QStringLiteral("Voltage")));
    const int cycles = properties.value(QStringLiteral("ChargeCycles"), -1).toInt();
    battery->cycleCount = cycles > 0 ? cycles : -1;

    const qint64 toEmpty = properties.value(QStringLiteral("TimeToEmpty")).toLongLong();
    const qint64 toFull = properties.value(QStringLiteral("TimeToFull")).toLongLong();
    if (battery->state == BatterySnapshot::State::Discharging && toEmpty > 0) {
        battery->secondsRemaining = double(toEmpty);
    } else if (battery->state == BatterySnapshot::State::Charging && toFull > 0) {
        battery->secondsRemaining = double(toFull);
    }
    return true;
}
