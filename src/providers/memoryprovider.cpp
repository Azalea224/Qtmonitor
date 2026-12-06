#include "memoryprovider.h"

#include <QFile>
#include <QTextStream>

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

ZramDevice readZram(const QString &root, const QString &name)
{
    const QString base = root + QStringLiteral("/sys/block/") + name;
    ZramDevice device;
    device.name = name;
    device.diskSizeBytes = readLine(base + QStringLiteral("/disksize")).toULongLong();
    // "lzo-rle lzo lz4 lz4hc [zstd] deflate": the bracketed one is in use.
    const QStringList algorithms =
        readLine(base + QStringLiteral("/comp_algorithm")).split(QLatin1Char(' '),
                                                                  Qt::SkipEmptyParts);
    for (const QString &algorithm : algorithms) {
        if (algorithm.startsWith(QLatin1Char('[')) && algorithm.endsWith(QLatin1Char(']'))) {
            device.algorithm = algorithm.mid(1, algorithm.size() - 2);
        }
    }
    // mm_stat: orig_data_size compr_data_size mem_used_total mem_limit
    // mem_used_max same_pages pages_compacted huge_pages huge_pages_since,
    // the first three in bytes.
    const QStringList fields = readLine(base + QStringLiteral("/mm_stat"))
                                   .split(QLatin1Char(' '), Qt::SkipEmptyParts);
    if (fields.size() >= 3) {
        bool ok[3] = {};
        const qint64 original = fields.at(0).toLongLong(&ok[0]);
        const qint64 compressed = fields.at(1).toLongLong(&ok[1]);
        const qint64 used = fields.at(2).toLongLong(&ok[2]);
        if (ok[0] && ok[1] && ok[2]) {
            device.originalBytes = original;
            device.compressedBytes = compressed;
            device.memoryUsedBytes = used;
        }
    }
    return device;
}

} // namespace

QStringList activeSwapDevices(const QString &root)
{
    QStringList devices;
    QFile file(root + QStringLiteral("/proc/swaps"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return devices;
    }
    QTextStream in(&file);
    // The first line is the column header. As with meminfo, never atEnd().
    QString line = in.readLine();
    while (!(line = in.readLine()).isNull()) {
        // Columns are padded with spaces and tabs alike.
        const QStringList fields = line.simplified().split(QLatin1Char(' '));
        if (fields.size() < 2) {
            continue;
        }
        const QString &filename = fields.at(0);
        const QString &type = fields.at(1);
        if (type == QLatin1String("partition") && filename.startsWith(QLatin1String("/dev/"))) {
            devices.append(filename.mid(5));
        }
    }
    return devices;
}

ProcfsMemoryProvider::ProcfsMemoryProvider(QString root)
    : m_root(std::move(root))
{
}

bool ProcfsMemoryProvider::isAvailable() const
{
    return QFile::exists(m_root + QStringLiteral("/proc/meminfo"));
}

MemorySnapshot ProcfsMemoryProvider::sample()
{
    MemorySnapshot snapshot;

    QFile file(m_root + QStringLiteral("/proc/meminfo"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return snapshot;
    }

    quint64 memTotalKb = 0, memAvailableKb = 0, swapTotalKb = 0, swapFreeKb = 0;
    quint64 memFreeKb = 0, cachedKb = 0, buffersKb = 0, dirtyKb = 0, writebackKb = 0;
    quint64 committedKb = 0, commitLimitKb = 0;

    QTextStream in(&file);
    // Do NOT loop on atEnd(): procfs files report st_size 0, which makes
    // atEnd() return true immediately. Loop until readLine() yields null.
    QString line;
    while (!(line = in.readLine()).isNull()) {
        const int colon = line.indexOf(QLatin1Char(':'));
        if (colon < 0) {
            continue;
        }
        const QString key = line.left(colon);
        // Values in meminfo are KiB, optionally with a trailing "kB" unit
        const quint64 valueKb = line.mid(colon + 1).simplified()
                                    .split(QLatin1Char(' ')).first().toULongLong();

        if (key == QLatin1String("MemTotal")) {
            memTotalKb = valueKb;
        } else if (key == QLatin1String("MemAvailable")) {
            memAvailableKb = valueKb;
        } else if (key == QLatin1String("SwapTotal")) {
            swapTotalKb = valueKb;
        } else if (key == QLatin1String("SwapFree")) {
            swapFreeKb = valueKb;
        } else if (key == QLatin1String("MemFree")) {
            memFreeKb = valueKb;
        } else if (key == QLatin1String("Cached")) {
            cachedKb = valueKb;
        } else if (key == QLatin1String("Buffers")) {
            buffersKb = valueKb;
        } else if (key == QLatin1String("Dirty")) {
            dirtyKb = valueKb;
        } else if (key == QLatin1String("Writeback")) {
            writebackKb = valueKb;
        } else if (key == QLatin1String("Committed_AS")) {
            committedKb = valueKb;
        } else if (key == QLatin1String("CommitLimit")) {
            commitLimitKb = valueKb;
        }
    }

    snapshot.memTotalBytes = memTotalKb * 1024;
    snapshot.memAvailableBytes = memAvailableKb * 1024;
    snapshot.memUsedBytes = memTotalKb > memAvailableKb
        ? (memTotalKb - memAvailableKb) * 1024 : 0;
    snapshot.swapTotalBytes = swapTotalKb * 1024;
    snapshot.swapFreeBytes = swapFreeKb * 1024;
    snapshot.swapUsedBytes = swapTotalKb > swapFreeKb
        ? (swapTotalKb - swapFreeKb) * 1024 : 0;

    snapshot.memFreeBytes = memFreeKb * 1024;
    snapshot.cachedBytes = (cachedKb + buffersKb) * 1024;
    snapshot.dirtyBytes = (dirtyKb + writebackKb) * 1024;
    snapshot.committedBytes = committedKb * 1024;
    snapshot.commitLimitBytes = commitLimitKb * 1024;

    // MemAvailable is an estimate and MemFree a snapshot, read a moment
    // apart; clamping each part to what is left keeps the sum exact.
    const quint64 availableKb = qMin(memAvailableKb, memTotalKb);
    const quint64 freeKb = qMin(memFreeKb, availableKb);
    const quint64 reclaimableKb = availableKb - freeKb;
    const quint64 compositionDirtyKb = qMin(dirtyKb + writebackKb, reclaimableKb);
    snapshot.compositionFreeBytes = freeKb * 1024;
    snapshot.compositionDirtyBytes = compositionDirtyKb * 1024;
    snapshot.compositionCacheBytes = (reclaimableKb - compositionDirtyKb) * 1024;

    for (const QString &device : activeSwapDevices(m_root)) {
        if (device.startsWith(QLatin1String("zram"))) {
            snapshot.zram.append(readZram(m_root, device));
        }
    }
    return snapshot;
}
