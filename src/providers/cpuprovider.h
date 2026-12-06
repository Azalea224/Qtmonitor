#pragma once

#include <QString>
#include <QVector>

struct CpuSnapshot {
    double totalPercent = 0.0;
    QVector<double> perCorePercents;
    int coreCount = 0;
    quint64 contextSwitches = 0;
    quint64 interrupts = 0;
    double currentFreqGhz = 0.0; // mean of /proc/cpuinfo "cpu MHz"

    // System-wide counts shown beside the CPU graph. -1 means the file could
    // not be read, which the page shows as an em dash rather than a zero.
    int processCount = -1;        // numeric directories in /proc
    int threadCount = -1;         // scheduling entities, /proc/loadavg field 4
    qint64 openFiles = -1;        // allocated file handles, /proc/sys/fs/file-nr
    double uptimeSeconds = -1.0;  // /proc/uptime field 1
};

// Abstract CPU metrics source. Implementations must be cheap to call at a
// ~1s cadence and never block on I/O beyond reading /proc or /sys.
class ICpuProvider
{
public:
    virtual ~ICpuProvider() = default;
    virtual bool isAvailable() const = 0;
    virtual CpuSnapshot sample() = 0;
};

// Default provider: reads /proc/stat and computes utilization from the
// delta between consecutive samples. The first sample after construction
// reports 0% since no delta exists yet.
class ProcfsCpuProvider final : public ICpuProvider
{
public:
    // `root` is prepended to every /proc path. Empty means the real
    // filesystem, which is what the application always uses; the tests point
    // it at a directory of captured kernel output so the parsing and the
    // delta arithmetic can be exercised without a live machine underneath.
    explicit ProcfsCpuProvider(QString root = QString());

    bool isAvailable() const override;
    CpuSnapshot sample() override;

private:
    struct CoreTimes {
        quint64 idle = 0;
        quint64 total = 0;
    };

    bool parseStat(QVector<CoreTimes> &coresOut,
                   quint64 &ctxtOut, quint64 &intrOut) const;
    double meanFreqGhzFromCpuinfo() const;
    void readSystemCounts(CpuSnapshot &snapshot) const;

    QString m_root;
    QVector<CoreTimes> m_previous;
    bool m_havePrevious = false;
};
