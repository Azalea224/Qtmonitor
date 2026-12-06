#pragma once

#include <QStringList>
#include <QVector>

#include "../providers/diskprovider.h"
#include "resourcepage.h"

class QGridLayout;
class QLabel;
class HistoryGraph;
class Sampler;

// One page per block device: active time and transfer rate graphs, live
// figures, the hardware description and the filesystems living on it.
class DiskPage : public ResourcePage
{
    Q_OBJECT

public:
    // `index` numbers the page title ("Disk 0") in sidebar order.
    DiskPage(Sampler *sampler, const DiskDeviceInfo &device, int index,
             QWidget *parent = nullptr);

private:
    void updateFilesystems(const QVector<DiskMountInfo> &mounts);
    void onDiskSample(const QVector<DiskSnapshot> &snapshots);

    const DiskDeviceInfo m_device;

    HistoryGraph *m_activeGraph = nullptr;
    HistoryGraph *m_throughputGraph = nullptr;
    int m_activeSeries = -1;
    int m_readSeries = -1;
    int m_writeSeries = -1;

    QLabel *m_activeStat = nullptr;
    QLabel *m_queueStat = nullptr;
    QLabel *m_readStat = nullptr;
    QLabel *m_writeStat = nullptr;

    QLabel *m_filesystemsHeading = nullptr;
    QWidget *m_filesystems = nullptr;
    QGridLayout *m_filesystemsGrid = nullptr;
    // Rebuilding the rows every tick would fight text selection, so they are
    // only rebuilt when the set of mount points actually changes.
    QStringList m_filesystemKeys;
    QVector<QLabel *> m_filesystemValues;
};
