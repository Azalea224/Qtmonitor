#pragma once

#include <QHash>
#include <QVector>
#include <QWidget>

#include "../providers/batteryprovider.h"
#include "../providers/cpuprovider.h"
#include "../providers/diskprovider.h"
#include "../providers/gpuprovider.h"
#include "../providers/hwmonprovider.h"
#include "../providers/memoryprovider.h"
#include "../providers/networkprovider.h"

class QAbstractButton;
class QButtonGroup;
class BatteryPage;
class QScrollArea;
class QStackedWidget;
class QVBoxLayout;
class Sampler;
class SummaryRow;

// Performance view, after Mission Center: a "Devices" list on the left (CPU,
// Memory, one row per GPU, disk and network interface, then Sensors), each
// row a thumbnail graph with live values, and the selected device's page
// filling the rest.
class PerformancePage : public QWidget
{
    Q_OBJECT

public:
    explicit PerformancePage(Sampler *sampler, QWidget *parent = nullptr);

    // The device list on the left; the header's sidebar toggle and F9.
    void setSidebarVisible(bool visible);
    bool isSidebarVisible() const;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void addGpuResources(Sampler *sampler);
    void addDiskResources(Sampler *sampler);
    void addNetworkResources(Sampler *sampler);
    void addSensorResources(Sampler *sampler);
    // Appends the row before the stretch, or at `layoutIndex` when given.
    SummaryRow *addResource(const QString &heading, const QColor &color, QWidget *page,
                            int layoutIndex = -1);
    // Deletes a row and its page; selects CPU if it was the one shown.
    void removeResource(SummaryRow *row);
    void onCpuSample(const CpuSnapshot &snapshot);
    void onMemorySample(const MemorySnapshot &snapshot);
    void onGpuSample(const QVector<GpuSnapshot> &snapshots);
    void onDiskSample(const QVector<DiskSnapshot> &snapshots);
    void onNetworkSample(const QVector<NetworkSnapshot> &snapshots);
    void onSensorsSample(const QVector<SensorChipSnapshot> &snapshots);
    // Adds rows for new batteries, drops those that are gone, updates the rest.
    void onBatteriesSample(const QVector<BatterySnapshot> &batteries);

    QScrollArea *m_sidebar;
    QWidget *m_column;
    QVBoxLayout *m_rowsLayout;
    QButtonGroup *m_rows;
    QStackedWidget *m_stack;
    SummaryRow *m_cpuRow;
    SummaryRow *m_memRow;
    // Keyed by PCI address, the identity every GPU backend agrees on.
    QHash<QString, SummaryRow *> m_gpuRows;
    // Both keyed by kernel name, the identity /proc and /sys agree on.
    QHash<QString, SummaryRow *> m_diskRows;
    QHash<QString, SummaryRow *> m_networkRows;
    // One row for all chips, not one per chip: six sensor chips would swamp
    // the list for what is really one question.
    SummaryRow *m_sensorsRow = nullptr;

    // Rows come and go at runtime, so pages are looked up by row rather than
    // by stack index, which would shift under a removal.
    QHash<QAbstractButton *, QWidget *> m_pages;

    // Keyed by power_supply name (or UPower object path). The number in
    // "Battery N" is the lowest free one when the battery appears and is
    // kept while it stays.
    struct BatteryEntry {
        SummaryRow *row = nullptr;
        BatteryPage *page = nullptr;
        int number = 0;
    };
    QHash<QString, BatteryEntry> m_batteries;

    static constexpr int kHistorySeconds = 60;
};
