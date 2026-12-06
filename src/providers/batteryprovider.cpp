#include "batteryprovider.h"

#include <QDir>
#include <QFile>
#include <QHash>

#include <cmath>
#include <utility>

namespace {

QString readLine(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromUtf8(file.readLine()).trimmed();
}

// A sysfs number, or NaN when the attribute is absent or unreadable.
double readNumber(const QString &path)
{
    bool ok = false;
    const double value = readLine(path).toDouble(&ok);
    return ok ? value : std::nan("");
}

// KEY=value lines of a uevent file.
QHash<QString, QString> readUevent(const QString &path)
{
    QHash<QString, QString> values;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return values;
    }
    // sysfs files report size 4096, not their length: read until no line.
    while (true) {
        const QByteArray line = file.readLine();
        if (line.isEmpty()) {
            break;
        }
        const int equals = line.indexOf('=');
        if (equals > 0) {
            values.insert(QString::fromUtf8(line.left(equals)),
                          QString::fromUtf8(line.mid(equals + 1)).trimmed());
        }
    }
    return values;
}

BatterySnapshot::State parseState(const QString &status)
{
    if (status == QLatin1String("Charging")) {
        return BatterySnapshot::State::Charging;
    }
    if (status == QLatin1String("Discharging")) {
        return BatterySnapshot::State::Discharging;
    }
    if (status == QLatin1String("Not charging")) {
        return BatterySnapshot::State::NotCharging;
    }
    if (status == QLatin1String("Full")) {
        return BatterySnapshot::State::Full;
    }
    return BatterySnapshot::State::Unknown;
}

// Micro-units to whole units, NaN to -1.
double scaled(double micro)
{
    return std::isnan(micro) ? -1.0 : micro / 1e6;
}

BatterySnapshot readBattery(const QString &base, const QString &name)
{
    const auto attr = [&base](const char *file) {
        return base + QLatin1Char('/') + QLatin1String(file);
    };

    BatterySnapshot battery;
    battery.id = name;
    // Peripherals say "Device"; a laptop pack says "System" or, on most
    // drivers, nothing at all.
    battery.system = readLine(attr("scope")) != QLatin1String("Device");
    battery.state = parseState(readLine(attr("status")));
    battery.manufacturer = readLine(attr("manufacturer"));
    battery.technology = readLine(attr("technology"));
    if (battery.technology == QLatin1String("Unknown")) {
        battery.technology.clear();
    }

    const QHash<QString, QString> hid = readUevent(attr("device/uevent"));
    battery.name = readLine(attr("model_name"));
    if (battery.name.isEmpty()) {
        battery.name = hid.value(QStringLiteral("HID_NAME"));
    }
    if (battery.name.isEmpty()) {
        battery.name = name;
    }
    battery.serial = readLine(attr("serial_number"));
    if (battery.serial.isEmpty()) {
        battery.serial = hid.value(QStringLiteral("HID_UNIQ"));
    }

    const double capacity = readNumber(attr("capacity"));
    battery.percent = std::isnan(capacity) ? -1.0 : qBound(0.0, capacity, 100.0);
    battery.capacityLevel = readLine(attr("capacity_level"));
    if (battery.capacityLevel == QLatin1String("Unknown")) {
        battery.capacityLevel.clear();
    }

    battery.voltageV = scaled(readNumber(attr("voltage_now")));
    // Energy in µWh, or charge in µAh that needs a voltage to become energy.
    // The design voltage is the honest one for full/design figures; the
    // present voltage is the fallback when a driver omits it.
    double energyNow = readNumber(attr("energy_now"));
    double energyFull = readNumber(attr("energy_full"));
    double energyDesign = readNumber(attr("energy_full_design"));
    if (std::isnan(energyNow) && std::isnan(energyFull)) {
        double volts = scaled(readNumber(attr("voltage_min_design")));
        if (volts <= 0.0) {
            volts = battery.voltageV;
        }
        if (volts > 0.0) {
            energyNow = readNumber(attr("charge_now")) * volts;
            energyFull = readNumber(attr("charge_full")) * volts;
            energyDesign = readNumber(attr("charge_full_design")) * volts;
        }
    }
    battery.energyNowWh = scaled(energyNow);
    battery.energyFullWh = scaled(energyFull);
    battery.energyFullDesignWh = scaled(energyDesign);

    // Some drivers sign the rate by direction; only its size is wanted.
    double power = readNumber(attr("power_now"));
    if (std::isnan(power)) {
        const double current = readNumber(attr("current_now"));
        if (!std::isnan(current) && battery.voltageV > 0.0) {
            power = current * battery.voltageV;
        }
    }
    battery.powerW = std::isnan(power) ? -1.0 : std::fabs(power) / 1e6;

    // Zero is what a driver without a counter reports, not a new battery.
    const double cycles = readNumber(attr("cycle_count"));
    battery.cycleCount = std::isnan(cycles) || cycles <= 0.0 ? -1 : int(cycles);

    // Only from a measured rate: a percentage-only device gets no estimate.
    if (battery.powerW > 0.0 && battery.energyNowWh >= 0.0) {
        if (battery.state == BatterySnapshot::State::Discharging) {
            battery.secondsRemaining = battery.energyNowWh / battery.powerW * 3600.0;
        } else if (battery.state == BatterySnapshot::State::Charging
                   && battery.energyFullWh > battery.energyNowWh) {
            battery.secondsRemaining =
                (battery.energyFullWh - battery.energyNowWh) / battery.powerW * 3600.0;
        }
    }
    return battery;
}

} // namespace

SysfsBatteryProvider::SysfsBatteryProvider(QString root)
    : m_root(std::move(root))
{
}

QVector<BatterySnapshot> SysfsBatteryProvider::sample() const
{
    QVector<BatterySnapshot> batteries;
    const QDir dir(m_root + QStringLiteral("/sys/class/power_supply"));
    // Sorted, so the order (and the "Battery N" numbering that follows it)
    // does not depend on the order the kernel registered them in.
    const QStringList names = dir.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : names) {
        const QString base = dir.absoluteFilePath(name);
        if (readLine(base + QStringLiteral("/type")) != QLatin1String("Battery")) {
            continue; // mains adapters, USB ports
        }
        // A laptop bay with the pack removed stays listed with present = 0.
        if (readLine(base + QStringLiteral("/present")) == QLatin1String("0")) {
            continue;
        }
        batteries.append(readBattery(base, name));
    }
    return batteries;
}
