#pragma once

#include <QHash>
#include <QObject>
#include <QStringList>
#include <QVariantMap>
#include <QVector>

#include "batteryprovider.h"

class QDBusObjectPath;
class QDBusPendingCallWatcher;

// The batteries only UPower knows about, to add to the ones read from
// /sys/class/power_supply: Bluetooth devices whose level arrives through
// BlueZ, for one. Anything UPower reads from sysfs itself (its NativePath is
// a power_supply name) is left to SysfsBatteryProvider.
//
// UPower is optional. Every call is asynchronous; a daemon that is not there
// or does not answer is not asked again, and contributes nothing — no hint,
// since sysfs is the primary source and already covers most machines.
class UpowerBatteries : public QObject
{
    Q_OBJECT

public:
    explicit UpowerBatteries(QObject *parent = nullptr);

    // The latest readings of UPower-only batteries, skipping those whose
    // native path is one of `sysfsNames`, and asks for fresh ones.
    QVector<BatterySnapshot> sample(const QStringList &sysfsNames);

private slots:
    void onDeviceAdded(const QDBusObjectPath &path);
    void onDeviceRemoved(const QDBusObjectPath &path);

private:
    struct Device {
        QVariantMap properties;
        bool pending = false;
    };

    void enumerate();
    void requestProperties(const QString &path);
    static bool toSnapshot(const QString &path, const QVariantMap &properties,
                           BatterySnapshot *battery);

    bool m_failed = false;
    bool m_enumerated = false;
    bool m_enumerating = false;
    QHash<QString, Device> m_devices; // by object path
};
