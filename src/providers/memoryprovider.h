#pragma once

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

// A zram device in use as swap: compressed RAM. It is memory, not a disk, so
// the Memory page shows it and the disk list leaves it out.
struct ZramDevice {
    QString name;            // "zram0"
    quint64 diskSizeBytes = 0; // how much uncompressed data it can hold
    QString algorithm;       // the selected one, "zstd"; empty when unread
    // From mm_stat (Documentation/admin-guide/blockdev/zram.rst), each -1
    // when unreadable: the data stored, its compressed size, and the RAM the
    // device really takes including allocator overhead.
    qint64 originalBytes = -1;
    qint64 compressedBytes = -1;
    qint64 memoryUsedBytes = -1;
};

// Kernel names ("zram0", "sda2") of the block devices /proc/swaps lists as
// active swap, read under `root`. Swap files are left out.
QStringList activeSwapDevices(const QString &root);

struct MemorySnapshot {
    quint64 memTotalBytes = 0;
    quint64 memAvailableBytes = 0; // MemAvailable: estimate of usable memory
    quint64 memUsedBytes = 0;      // total - available
    quint64 swapTotalBytes = 0;
    quint64 swapFreeBytes = 0;
    quint64 swapUsedBytes = 0;

    quint64 memFreeBytes = 0;     // MemFree: touched by nothing at all
    quint64 cachedBytes = 0;      // Cached + Buffers
    quint64 dirtyBytes = 0;       // Dirty + Writeback: cache not yet on disk
    quint64 committedBytes = 0;   // Committed_AS
    quint64 commitLimitBytes = 0; // CommitLimit

    // The memory composition bar: three parts that add up to MemTotal by
    // construction, so the bar can never over- or under-fill.
    //   used       = MemTotal - MemAvailable (as memUsedBytes)
    //   dirty      = Dirty + Writeback, capped at what is reclaimable
    //   reclaimable cache = MemAvailable - MemFree - dirty
    //   free       = MemFree, capped at MemAvailable
    quint64 compositionDirtyBytes = 0;
    quint64 compositionCacheBytes = 0;
    quint64 compositionFreeBytes = 0;

    // zram devices active as swap; empty when swap is on disk or absent.
    QVector<ZramDevice> zram;
};

// Abstract memory metrics source.
class IMemoryProvider
{
public:
    virtual ~IMemoryProvider() = default;
    virtual bool isAvailable() const = 0;
    virtual MemorySnapshot sample() = 0;
};

// Default provider: reads /proc/meminfo.
class ProcfsMemoryProvider final : public IMemoryProvider
{
public:
    // See ProcfsCpuProvider: empty root means the real /proc.
    explicit ProcfsMemoryProvider(QString root = QString());

    bool isAvailable() const override;
    MemorySnapshot sample() override;

private:
    QString m_root;
};
