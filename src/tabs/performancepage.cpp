#include "performancepage.h"

#include <QButtonGroup>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QSet>
#include <QStackedWidget>
#include <QVBoxLayout>

#include "../formatting.h"
#include "../providers/hardwareinfo.h"
#include "../sampler.h"
#include "../settings.h"
#include "batterypage.h"
#include "cpupage.h"
#include "diskpage.h"
#include "gpupage.h"
#include "memorypage.h"
#include "networkpage.h"
#include "resourcecolors.h"
#include "sensorspage.h"
#include "summaryrow.h"
#include "theming.h"

namespace {

constexpr int kSidebarWidth = 300;

QString gib(quint64 bytes)
{
    return QString::number(bytes / 1073741824.0, 'f', 1);
}

} // namespace

PerformancePage::PerformancePage(Sampler *sampler, QWidget *parent)
    : QWidget(parent)
    , m_sidebar(new QScrollArea(this))
    , m_column(new QWidget)
    , m_rowsLayout(new QVBoxLayout(m_column))
    , m_rows(new QButtonGroup(this))
    , m_stack(new QStackedWidget(this))
{
    m_rows->setExclusive(true);
    m_rowsLayout->setContentsMargins(8, 8, 8, 8);
    m_rowsLayout->setSpacing(2);

    auto *heading = new QLabel(tr("Devices"), m_column);
    heading->setFont(theming::headingFont(font()));
    heading->setContentsMargins(8, 2, 0, 6);
    m_rowsLayout->addWidget(heading);

    m_cpuRow = addResource(tr("CPU"), resourcecolors::cpu(), new CpuPage(sampler, this));
    m_cpuRow->setLines(QStringLiteral("—"), loadCpuStaticInfo().modelName);
    m_memRow = addResource(tr("Memory"), resourcecolors::memory(),
                           new MemoryPage(sampler, this));
    addGpuResources(sampler);
    addDiskResources(sampler);
    addNetworkResources(sampler);
    addSensorResources(sampler);
    m_rowsLayout->addStretch(1);

    m_sidebar->setWidget(m_column);
    m_sidebar->setWidgetResizable(true);
    m_sidebar->setFrameShape(QFrame::NoFrame);
    m_sidebar->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_sidebar->setFixedWidth(kSidebarWidth);

    connect(m_rows, &QButtonGroup::buttonClicked, this, [this](QAbstractButton *row) {
        if (QWidget *page = m_pages.value(row)) {
            m_stack->setCurrentWidget(page);
        }
    });
    m_cpuRow->setChecked(true);

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    // One pixel between the list and the page, where paintEvent draws the
    // same hairline as under the header. Spacing only applies between
    // visible items, so hiding the list removes the gap too.
    layout->setSpacing(1);
    layout->addWidget(m_sidebar);
    layout->addWidget(m_stack, 1);

    connect(sampler, &Sampler::cpuSampled, this, &PerformancePage::onCpuSample);
    connect(sampler, &Sampler::memorySampled, this, &PerformancePage::onMemorySample);
    connect(sampler, &Sampler::gpuSampled, this, &PerformancePage::onGpuSample);
    connect(sampler, &Sampler::diskSampled, this, &PerformancePage::onDiskSample);
    connect(sampler, &Sampler::networkSampled, this, &PerformancePage::onNetworkSample);
    connect(sampler, &Sampler::sensorsSampled, this, &PerformancePage::onSensorsSample);
    connect(sampler, &Sampler::batteriesSampled, this, &PerformancePage::onBatteriesSample);
}

void PerformancePage::addGpuResources(Sampler *sampler)
{
    const QVector<GpuDeviceInfo> gpus = sampler->gpus().devices();
    for (int i = 0; i < gpus.size(); ++i) {
        const GpuDeviceInfo &device = gpus.at(i);
        // Numbered only when there is more than one card to tell apart.
        const QString heading = gpus.size() > 1 ? tr("GPU %1").arg(i) : tr("GPU");
        SummaryRow *row = addResource(heading, resourcecolors::gpu(),
                                      new GpuPage(sampler, device, heading, this));
        row->setLines(device.name, device.metricsAvailable ? QStringLiteral("—")
                                                           : tr("No readings"));
        m_gpuRows.insert(device.id, row);
    }
}

void PerformancePage::addDiskResources(Sampler *sampler)
{
    const QVector<DiskDeviceInfo> disks = sampler->disks();
    for (int i = 0; i < disks.size(); ++i) {
        const DiskDeviceInfo &device = disks.at(i);
        // "Disk 0 (nvme0n1)": the kernel name is what every other Linux tool
        // calls the device; the model goes on the first line.
        SummaryRow *row = addResource(tr("Disk %1 (%2)").arg(i).arg(device.id),
                                      resourcecolors::disk(),
                                      new DiskPage(sampler, device, i, this));
        row->setLines(device.kind, QStringLiteral("—"));
        m_diskRows.insert(device.id, row);
    }
}

void PerformancePage::addNetworkResources(Sampler *sampler)
{
    const QVector<NetworkDeviceInfo> interfaces = sampler->networkInterfaces();
    for (const NetworkDeviceInfo &device : interfaces) {
        SummaryRow *row = addResource(device.kind, resourcecolors::network(),
                                      new NetworkPage(sampler, device, this));
        row->setLines(device.id, QStringLiteral("—"));
        // Throughput has no ceiling to be a percentage of.
        row->setAutoScale(true);
        m_networkRows.insert(device.id, row);
    }
}

void PerformancePage::addSensorResources(Sampler *sampler)
{
    const QVector<SensorChipInfo> chips = sampler->sensorChips();
    if (chips.isEmpty()) {
        // No hwmon chip at all gets no row, as a GPU-less machine gets no
        // GPU row: an empty page would be worse than an absent one.
        return;
    }
    m_sensorsRow = addResource(tr("Sensors"), resourcecolors::sensors(),
                               new SensorsPage(sampler, chips, this));
    QStringList names;
    for (const SensorChipInfo &chip : chips) {
        if (!names.contains(chip.displayName)) {
            names.append(chip.displayName);
        }
    }
    m_sensorsRow->setLines(QStringLiteral("—"), names.join(QStringLiteral(" · ")));
    // The thumbnail plots the hottest reading on a fixed 0–100 °C scale. An
    // auto-scaled one turns a steady temperature into a solid block, since
    // its own peak is always the top of the box.
}

void PerformancePage::setSidebarVisible(bool visible)
{
    m_sidebar->setVisible(visible);
}

void PerformancePage::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);
    if (m_sidebar->isHidden()) {
        return;
    }
    QPainter painter(this);
    QColor rule = palette().color(QPalette::WindowText);
    rule.setAlpha(36);
    painter.fillRect(QRect(m_sidebar->geometry().right() + 1, 0, 1, height()), rule);
}

bool PerformancePage::isSidebarVisible() const
{
    return !m_sidebar->isHidden();
}

SummaryRow *PerformancePage::addResource(const QString &heading, const QColor &color,
                                         QWidget *page, int layoutIndex)
{
    auto *row = new SummaryRow(heading, kHistorySeconds, m_column);
    row->setGraphColor(color);
    m_stack->addWidget(page);
    m_rows->addButton(row);
    m_pages.insert(row, page);
    if (layoutIndex >= 0) {
        m_rowsLayout->insertWidget(layoutIndex, row);
        // Tab follows the list, not creation order.
        QWidget *before = m_rowsLayout->itemAt(layoutIndex - 1)
            ? m_rowsLayout->itemAt(layoutIndex - 1)->widget() : nullptr;
        QWidget *after = m_rowsLayout->itemAt(layoutIndex + 1)
            ? m_rowsLayout->itemAt(layoutIndex + 1)->widget() : nullptr;
        if (qobject_cast<SummaryRow *>(before)) {
            setTabOrder(before, row);
        }
        if (qobject_cast<SummaryRow *>(after)) {
            setTabOrder(row, after);
        }
    } else {
        m_rowsLayout->addWidget(row);
    }
    return row;
}

void PerformancePage::removeResource(SummaryRow *row)
{
    QWidget *page = m_pages.take(row);
    if (row->isChecked()) {
        m_cpuRow->setChecked(true);
        m_stack->setCurrentWidget(m_pages.value(m_cpuRow));
    }
    m_rows->removeButton(row);
    m_rowsLayout->removeWidget(row);
    row->deleteLater();
    if (page) {
        m_stack->removeWidget(page);
        page->deleteLater();
    }
}

void PerformancePage::onBatteriesSample(const QVector<BatterySnapshot> &batteries)
{
    QSet<QString> present;
    for (const BatterySnapshot &battery : batteries) {
        present.insert(battery.id);
    }
    for (auto it = m_batteries.begin(); it != m_batteries.end();) {
        if (present.contains(it.key())) {
            ++it;
        } else {
            removeResource(it->row);
            it = m_batteries.erase(it);
        }
    }

    for (const BatterySnapshot &battery : batteries) {
        auto it = m_batteries.find(battery.id);
        if (it == m_batteries.end()) {
            QSet<int> taken;
            for (const BatteryEntry &entry : std::as_const(m_batteries)) {
                taken.insert(entry.number);
            }
            int number = 0;
            while (taken.contains(number)) {
                ++number;
            }
            const QString heading = tr("Battery %1").arg(number);
            auto *page = new BatteryPage(heading, battery, this);
            // After the network interfaces, before Sensors (or the stretch
            // that closes the list).
            const int index = m_sensorsRow ? m_rowsLayout->indexOf(m_sensorsRow)
                                           : m_rowsLayout->count() - 1;
            SummaryRow *row = addResource(heading, resourcecolors::battery(), page, index);
            it = m_batteries.insert(battery.id, BatteryEntry{row, page, number});
        } else {
            it->page->updateBattery(battery);
        }

        // Fixed 0–100 scale: a steady charge is a level, not a full box.
        if (battery.percent >= 0.0) {
            it->row->pushValue(battery.percent);
        }
        QString figure = battery.percent >= 0.0
            ? tr("%1%").arg(QString::number(battery.percent, 'f', 0))
            : (battery.capacityLevel.isEmpty() ? QStringLiteral("—")
                                               : BatteryPage::levelText(battery.capacityLevel));
        const QString state = BatteryPage::stateText(battery.state);
        if (battery.state == BatterySnapshot::State::Charging) {
            figure = tr("%1 · %2").arg(figure, state);
        }
        it->row->setLines(battery.name, figure);
    }
}

void PerformancePage::onCpuSample(const CpuSnapshot &snapshot)
{
    m_cpuRow->pushValue(snapshot.totalPercent);
    m_cpuRow->setFirstLine(tr("%1% · %2 GHz")
                               .arg(QString::number(snapshot.totalPercent, 'f', 0),
                                    QString::number(snapshot.currentFreqGhz, 'f', 2)));
}

void PerformancePage::onMemorySample(const MemorySnapshot &snapshot)
{
    const double usedPercent = snapshot.memTotalBytes > 0
        ? 100.0 * snapshot.memUsedBytes / snapshot.memTotalBytes
        : 0.0;
    m_memRow->pushValue(usedPercent);
    m_memRow->setLines(tr("%1 / %2 GiB (%3%)")
                           .arg(gib(snapshot.memUsedBytes), gib(snapshot.memTotalBytes),
                                QString::number(usedPercent, 'f', 0)),
                       snapshot.swapTotalBytes > 0
                           ? tr("Swap %1 / %2 GiB")
                                 .arg(gib(snapshot.swapUsedBytes),
                                      gib(snapshot.swapTotalBytes))
                           : tr("No swap"));
}

void PerformancePage::onDiskSample(const QVector<DiskSnapshot> &snapshots)
{
    // Active time, not throughput: it is already a percentage, and it is the
    // figure that says whether the disk is what holds the machine up.
    for (const DiskSnapshot &snapshot : snapshots) {
        if (SummaryRow *row = m_diskRows.value(snapshot.id)) {
            row->pushValue(snapshot.activePercent);
            row->setSecondLine(
                tr("%1% active").arg(QString::number(snapshot.activePercent, 'f', 0)));
        }
    }
}

void PerformancePage::onNetworkSample(const QVector<NetworkSnapshot> &snapshots)
{
    // One line has to stand for the whole interface here, so the thumbnail
    // plots both directions together; the page splits them.
    for (const NetworkSnapshot &snapshot : snapshots) {
        if (SummaryRow *row = m_networkRows.value(snapshot.id)) {
            row->pushValue(snapshot.receiveBytesPerSec + snapshot.sendBytesPerSec);
            row->setSecondLine(tr("S: %1  R: %2")
                              .arg(formatting::byteRate(snapshot.sendBytesPerSec),
                                   formatting::byteRate(snapshot.receiveBytesPerSec)));
        }
    }
}

void PerformancePage::onGpuSample(const QVector<GpuSnapshot> &snapshots)
{
    // Cards nothing can measure have a row but never a sample, so their
    // thumbnail stays flat rather than showing invented activity.
    for (const GpuSnapshot &snapshot : snapshots) {
        SummaryRow *row = m_gpuRows.value(snapshot.id);
        if (!row) {
            continue;
        }
        row->pushValue(qMax(0.0, snapshot.busyPercent));
        QStringList parts;
        parts.append(snapshot.busyPercent < 0.0
                         ? QStringLiteral("—")
                         : tr("%1%").arg(QString::number(snapshot.busyPercent, 'f', 0)));
        if (snapshot.temperatureC >= 0.0) {
            parts.append(Settings::instance().formatTemperature(snapshot.temperatureC));
        }
        row->setSecondLine(parts.join(QStringLiteral(" · ")));
    }
}

void PerformancePage::onSensorsSample(const QVector<SensorChipSnapshot> &snapshots)
{
    if (!m_sensorsRow) {
        return;
    }
    // The row summarises the machine with its hottest reading, the one
    // number a glance at it should answer. Temperature channels only: the
    // channel id is the sysfs prefix by construction, so a 1200 RPM fan
    // cannot masquerade as the peak. Unreadable channels carry -1.
    double hottest = -1.0;
    for (const SensorChipSnapshot &snapshot : snapshots) {
        for (const SensorReading &reading : snapshot.readings) {
            if (reading.channelId.startsWith(QLatin1String("temp"))) {
                hottest = qMax(hottest, reading.value);
            }
        }
    }
    if (hottest < 0.0) {
        return;
    }
    m_sensorsRow->pushValue(qMin(hottest, 100.0));
    m_sensorsRow->setFirstLine(
        tr("Hottest %1").arg(Settings::instance().formatTemperature(hottest)));
}
