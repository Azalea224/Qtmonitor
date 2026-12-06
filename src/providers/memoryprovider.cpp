#include "memoryprovider.h"

#include <QFile>
#include <QTextStream>

#include <utility>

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
    return snapshot;
}
