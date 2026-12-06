#pragma once

#include "../providers/batteryprovider.h"
#include "resourcepage.h"

class QLabel;
class HistoryGraph;

// One page per battery, a laptop's own or a peripheral's: charge over the
// last minute, its state, and whatever else the battery reports — rate,
// time remaining, health and cycles are only shown once it reports them.
//
// Batteries come and go at runtime (a controller switched off), so the
// Performance view creates and deletes these pages and feeds them itself
// instead of each page listening to the sampler.
class BatteryPage : public ResourcePage
{
    Q_OBJECT

public:
    BatteryPage(const QString &heading, const BatterySnapshot &battery,
                QWidget *parent = nullptr);

    void setHeading(const QString &heading);
    void updateBattery(const BatterySnapshot &battery);

    // "Charging", "Full", ...; empty when unknown. Shared with the sidebar row.
    static QString stateText(BatterySnapshot::State state);
    // A sysfs capacity_level ("Low", "Normal", ...) in the UI language.
    static QString levelText(const QString &level);
    // "2 h 05 min".
    static QString durationText(double seconds);

private:
    HistoryGraph *m_graph;
    int m_series = -1;
    QLabel *m_levelHint;

    QLabel *m_chargeStat;
    QLabel *m_stateStat;
    // Created the first time the battery reports the figure.
    QLabel *m_powerStat = nullptr;
    QLabel *m_timeStat = nullptr;
    QLabel *m_healthStat = nullptr;
    QLabel *m_cyclesStat = nullptr;

    QLabel *m_voltageValue = nullptr;
    QLabel *m_energyValue = nullptr;
};
