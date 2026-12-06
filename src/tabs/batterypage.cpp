#include "batterypage.h"

#include <QLabel>

#include "historygraph.h"
#include "resourcecolors.h"

namespace {

constexpr char kUnknown[] = "—";

} // namespace

BatteryPage::BatteryPage(const QString &heading, const BatterySnapshot &battery,
                         QWidget *parent)
    : ResourcePage(heading, resourcecolors::battery(), parent)
{
    setDeviceName(battery.name);

    m_graph = addGraph(tr("Charge"));
    m_graph->setYMax(100.0);
    m_graph->setYUnit(QStringLiteral("%"));
    m_series = m_graph->addSeries(tr("Charge"));
    m_levelHint = addGraphHint(
        tr("This device reports only a rough charge level, not a percentage."));
    m_levelHint->setVisible(false);

    m_chargeStat = addStat(tr("Charge"));
    m_stateStat = addStat(tr("State"));

    addDetail(tr("Manufacturer"), battery.manufacturer);
    addDetail(tr("Model"), battery.name);
    addDetail(tr("Serial"), battery.serial);
    addDetail(tr("Technology"), battery.technology);
    addDetail(tr("Type"), battery.system ? tr("System battery") : tr("Peripheral"));
    if (battery.voltageV > 0.0) {
        m_voltageValue = addDetail(tr("Voltage"), QLatin1String(kUnknown));
    }
    if (battery.energyNowWh >= 0.0 || battery.energyFullWh >= 0.0) {
        m_energyValue = addDetail(tr("Energy"), QLatin1String(kUnknown));
    }

    updateBattery(battery);
}

void BatteryPage::setHeading(const QString &heading)
{
    setTitle(heading);
}

QString BatteryPage::stateText(BatterySnapshot::State state)
{
    switch (state) {
    case BatterySnapshot::State::Charging: return tr("Charging");
    case BatterySnapshot::State::Discharging: return tr("Discharging");
    case BatterySnapshot::State::NotCharging: return tr("Not charging");
    case BatterySnapshot::State::Full: return tr("Full");
    case BatterySnapshot::State::Unknown: break;
    }
    return {};
}

QString BatteryPage::levelText(const QString &level)
{
    if (level == QLatin1String("Critical")) {
        return tr("Critical");
    }
    if (level == QLatin1String("Low")) {
        return tr("Low");
    }
    if (level == QLatin1String("Normal")) {
        return tr("Normal");
    }
    if (level == QLatin1String("High")) {
        return tr("High");
    }
    if (level == QLatin1String("Full")) {
        return tr("Full", "battery level");
    }
    return level; // a value newer than this list: shown as the kernel says it
}

QString BatteryPage::durationText(double seconds)
{
    if (seconds < 0.0) {
        return QLatin1String(kUnknown);
    }
    const qint64 minutes = qint64(seconds / 60.0 + 0.5);
    if (minutes < 60) {
        return tr("%1 min").arg(minutes);
    }
    return tr("%1 h %2 min").arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0'));
}

void BatteryPage::updateBattery(const BatterySnapshot &battery)
{
    // A level-only device has no number to plot; the hint says why.
    if (battery.percent >= 0.0) {
        m_graph->pushValue(m_series, battery.percent);
    }
    m_levelHint->setVisible(battery.percent < 0.0 && !battery.capacityLevel.isEmpty());

    if (battery.percent >= 0.0) {
        m_chargeStat->setText(tr("%1%").arg(QString::number(battery.percent, 'f', 0)));
    } else if (!battery.capacityLevel.isEmpty()) {
        m_chargeStat->setText(levelText(battery.capacityLevel));
    } else {
        m_chargeStat->setText(QLatin1String(kUnknown));
    }
    const QString state = stateText(battery.state);
    m_stateStat->setText(state.isEmpty() ? QLatin1String(kUnknown) : state);

    // Figures a peripheral never reports get no block at all; a laptop's
    // appear as soon as the battery has them.
    if (!m_powerStat && battery.powerW >= 0.0) {
        m_powerStat = addStat(tr("Power"));
    }
    if (m_powerStat) {
        m_powerStat->setText(battery.powerW >= 0.0
                                 ? tr("%1 W").arg(battery.powerW, 0, 'f', 1)
                                 : QLatin1String(kUnknown));
    }
    if (!m_timeStat && battery.secondsRemaining >= 0.0) {
        m_timeStat = addStat(tr("Time remaining"));
    }
    if (m_timeStat) {
        m_timeStat->setText(durationText(battery.secondsRemaining));
    }
    const bool hasHealth = battery.energyFullWh > 0.0 && battery.energyFullDesignWh > 0.0;
    if (!m_healthStat && hasHealth) {
        m_healthStat = addStat(tr("Health"));
    }
    if (m_healthStat) {
        // Capacity left against capacity new, the usual wear figure.
        m_healthStat->setText(
            hasHealth ? tr("%1%").arg(QString::number(
                            100.0 * battery.energyFullWh / battery.energyFullDesignWh, 'f', 0))
                      : QLatin1String(kUnknown));
    }
    if (!m_cyclesStat && battery.cycleCount >= 0) {
        m_cyclesStat = addStat(tr("Cycles"));
    }
    if (m_cyclesStat) {
        m_cyclesStat->setText(battery.cycleCount >= 0 ? QString::number(battery.cycleCount)
                                                      : QLatin1String(kUnknown));
    }

    if (m_voltageValue) {
        m_voltageValue->setText(battery.voltageV > 0.0
                                    ? tr("%1 V").arg(battery.voltageV, 0, 'f', 2)
                                    : QLatin1String(kUnknown));
    }
    if (m_energyValue) {
        const auto wh = [](double value) {
            return value >= 0.0 ? QString::number(value, 'f', 1) : QLatin1String(kUnknown);
        };
        m_energyValue->setText(
            battery.energyFullDesignWh > 0.0
                ? tr("%1 / %2 Wh (design %3 Wh)")
                      .arg(wh(battery.energyNowWh), wh(battery.energyFullWh),
                           wh(battery.energyFullDesignWh))
                : tr("%1 / %2 Wh").arg(wh(battery.energyNowWh), wh(battery.energyFullWh)));
    }
}
