#include "diskpage.h"

#include <QGridLayout>
#include <QLabel>

#include "../formatting.h"
#include "../sampler.h"
#include "historygraph.h"
#include "resourcecolors.h"

DiskPage::DiskPage(Sampler *sampler, const DiskDeviceInfo &device, int index,
                   QWidget *parent)
    : ResourcePage(tr("Disk %1 (%2)").arg(index).arg(device.id), resourcecolors::disk(),
                   parent)
    , m_device(device)
{
    setDeviceName(m_device.name);

    // Active time is a genuine percentage, so it gets a fixed 0..100 axis.
    // It answers whether the device had work outstanding, not how much data
    // moved.
    m_activeGraph = addGraph(tr("Active time"));
    m_activeGraph->setYUnit(QStringLiteral("%"));
    m_activeGraph->setYMax(100.0);
    m_activeSeries = m_activeGraph->addSeries(tr("Active"));

    // Throughput has no ceiling to plot against — a disk's rated speed is
    // marketing, and the real limit depends on the access pattern — so the
    // axis follows the data and the caption gives its current top.
    m_throughputGraph = addGraph(tr("Transfer rate"));
    m_throughputGraph->setAxisFormat(HistoryGraph::AxisFormat::ByteRate);
    m_throughputGraph->setAutoScale(true, 1024.0 * 1024.0);
    m_readSeries = m_throughputGraph->addSeries(tr("Read"));
    m_writeSeries = m_throughputGraph->addSeries(tr("Write"));
    m_throughputGraph->setSeriesDashed(m_writeSeries, true);
    m_throughputGraph->setDecorations(HistoryGraph::Caption | HistoryGraph::Legend);

    m_activeStat = addStat(tr("Active time"));
    m_queueStat = addStat(tr("Average queue"));
    m_readStat = addStat(tr("Read speed"));
    m_writeStat = addStat(tr("Write speed"));

    addDetail(tr("Device"), QStringLiteral("/dev/") + m_device.id);
    addDetail(tr("Type"), m_device.kind);
    addDetail(tr("Capacity"), formatting::bytes(m_device.sizeBytes));
    addDetail(tr("Bus address"), m_device.busPath);

    // Hidden until the first sample says whether anything is mounted: a swap
    // partition or a raw disk has no filesystem, and an empty heading is
    // worse than none.
    m_filesystemsHeading = addDetailHeading(tr("Filesystems"));
    m_filesystemsHeading->setVisible(false);
    m_filesystems = new QWidget;
    m_filesystemsGrid = new QGridLayout(m_filesystems);
    m_filesystemsGrid->setContentsMargins(0, 0, 0, 0);
    m_filesystemsGrid->setHorizontalSpacing(12);
    m_filesystemsGrid->setColumnStretch(1, 1);
    addDetailWidget(m_filesystems);
    m_filesystems->setVisible(false);

    connect(sampler, &Sampler::diskSampled, this, &DiskPage::onDiskSample);
}

void DiskPage::updateFilesystems(const QVector<DiskMountInfo> &mounts)
{
    QStringList keys;
    keys.reserve(mounts.size());
    for (const DiskMountInfo &mount : mounts) {
        keys.append(mount.mountPoints.join(QLatin1Char(' ')));
    }

    if (keys != m_filesystemKeys) {
        // The set of mount points changed, so the rows are rebuilt. Values are
        // updated in place otherwise, since tearing down a label the user is
        // mid-selection in would drop the selection every few seconds.
        m_filesystemKeys = keys;
        m_filesystemValues.clear();
        QLayoutItem *item = nullptr;
        while ((item = m_filesystemsGrid->takeAt(0)) != nullptr) {
            if (QWidget *widget = item->widget()) {
                forgetSecondary(qobject_cast<QLabel *>(widget));
                widget->deleteLater();
            }
            delete item;
        }

        int row = 0;
        for (const DiskMountInfo &mount : mounts) {
            // The extra paths go in the label text as a count and in the
            // tooltip in full, so the key column stays narrow.
            QString key = mount.mountPoints.first();
            if (mount.mountPoints.size() > 1) {
                key += tr(" (+%1)").arg(mount.mountPoints.size() - 1);
            }
            auto *keyLabel = markSecondary(new QLabel(key, m_filesystems));
            keyLabel->setToolTip(tr("%1 mounted at\n%2")
                                     .arg(mount.device,
                                          mount.mountPoints.join(QLatin1Char('\n'))));
            auto *valueLabel = new QLabel(QStringLiteral("—"), m_filesystems);
            valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
            valueLabel->setWordWrap(true);
            m_filesystemValues.append(valueLabel);
            m_filesystemsGrid->addWidget(keyLabel, row, 0,
                                         Qt::AlignLeft | Qt::AlignTop);
            m_filesystemsGrid->addWidget(valueLabel, row, 1,
                                         Qt::AlignLeft | Qt::AlignTop);
            ++row;
        }
        m_filesystemsHeading->setVisible(!mounts.isEmpty());
        m_filesystems->setVisible(!mounts.isEmpty());
    }

    for (int i = 0; i < mounts.size() && i < m_filesystemValues.size(); ++i) {
        const DiskMountInfo &mount = mounts.at(i);
        const double percent = mount.totalBytes > 0
            ? 100.0 * mount.usedBytes / mount.totalBytes
            : 0.0;
        m_filesystemValues.at(i)->setText(
            tr("%1 · %2 of %3 used (%4%)")
                .arg(mount.filesystem, formatting::bytes(mount.usedBytes),
                     formatting::bytes(mount.totalBytes),
                     QString::number(percent, 'f', 0)));
    }
}

void DiskPage::onDiskSample(const QVector<DiskSnapshot> &snapshots)
{
    for (const DiskSnapshot &snapshot : snapshots) {
        if (snapshot.id != m_device.id) {
            continue;
        }

        m_throughputGraph->pushValue(m_readSeries, snapshot.readBytesPerSec);
        m_throughputGraph->pushValue(m_writeSeries, snapshot.writeBytesPerSec);
        m_activeGraph->pushValue(m_activeSeries, snapshot.activePercent);

        m_activeStat->setText(
            tr("%1%").arg(QString::number(snapshot.activePercent, 'f', 0)));
        m_queueStat->setText(QString::number(snapshot.avgQueueLength, 'f', 2));
        m_readStat->setText(formatting::byteRate(snapshot.readBytesPerSec));
        m_writeStat->setText(formatting::byteRate(snapshot.writeBytesPerSec));

        updateFilesystems(snapshot.mounts);
        return;
    }
}
