#pragma once

#include <QString>
#include <QVector>

// One battery as the Performance view shows it: a laptop's own pack or a
// peripheral's (a headset, a game controller). Every reading the battery does
// not report is -1 (empty for text), shown as "—", never as a fake zero.
struct BatterySnapshot {
    // The power_supply name ("BAT0", "hidpp_battery_0"), or "upower:<object
    // path>" for a battery only UPower knows.
    QString id;
    // What to call it: the model, else the HID device's name (the DualSense
    // has no model_name of its own), else the supply name.
    QString name;
    QString manufacturer;
    QString serial;
    QString technology; // "Li-ion"
    // Powers the machine (a laptop battery) rather than a peripheral.
    bool system = false;

    enum class State { Unknown, Charging, Discharging, NotCharging, Full };
    State state = State::Unknown;

    double percent = -1.0;
    // "Low", "Normal", "High", "Full", "Critical": all some peripherals give
    // instead of a percentage. Empty when absent.
    QString capacityLevel;

    double energyNowWh = -1.0;
    double energyFullWh = -1.0;
    double energyFullDesignWh = -1.0;
    double powerW = -1.0; // rate of charge or discharge, always positive
    double voltageV = -1.0;
    int cycleCount = -1;
    // To empty while discharging, to full while charging.
    double secondsRemaining = -1.0;
};

// Batteries from /sys/class/power_supply. Re-scanned on every sample: a
// controller switched on or off must come and go without a restart, and the
// directory holds a handful of entries at most.
class SysfsBatteryProvider
{
public:
    // `root` is prepended to every /sys path; empty is the real filesystem.
    explicit SysfsBatteryProvider(QString root = QString());

    QVector<BatterySnapshot> sample() const;

private:
    QString m_root;
};
