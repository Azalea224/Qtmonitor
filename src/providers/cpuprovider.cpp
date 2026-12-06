#include "cpuprovider.h"

#include <QDirIterator>
#include <QFile>
#include <QTextStream>

#include <utility>

// Fields in /proc/stat per-line: user nice system idle iowait irq softirq
// steal guest guest_nice. guest* are already included in user/nice, so they
// are excluded from the total.

ProcfsCpuProvider::ProcfsCpuProvider(QString root)
    : m_root(std::move(root))
{
}

bool ProcfsCpuProvider::isAvailable() const
{
    return QFile::exists(m_root + QStringLiteral("/proc/stat"));
}

bool ProcfsCpuProvider::parseStat(QVector<CoreTimes> &coresOut,
                                  quint64 &ctxtOut, quint64 &intrOut) const
{
    QFile file(m_root + QStringLiteral("/proc/stat"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    coresOut.clear();
    ctxtOut = 0;
    intrOut = 0;

    QTextStream in(&file);
    // Do NOT loop on atEnd(): procfs files report st_size 0, which makes
    // atEnd() return true immediately. Loop until readLine() yields null.
    QString line;
    while (!(line = in.readLine()).isNull()) {
        if (line.startsWith(QLatin1String("cpu"))) {
            const QStringList parts = line.simplified().split(QLatin1Char(' '));
            // parts[0] is the label ("cpu" = aggregate, "cpuN" = core N)
            if (parts.size() < 5) {
                continue;
            }
            quint64 vals[8] = {0};
            const int count = qMin(parts.size() - 1, 8);
            for (int i = 0; i < count; ++i) {
                vals[i] = parts.at(i + 1).toULongLong();
            }
            CoreTimes t;
            t.idle = vals[3] + vals[4]; // idle + iowait
            t.total = vals[0] + vals[1] + vals[2] + vals[3] + vals[4]
                    + vals[5] + vals[6] + vals[7];
            coresOut.append(t);
        } else if (line.startsWith(QLatin1String("ctxt "))) {
            ctxtOut = line.mid(5).simplified().toULongLong();
        } else if (line.startsWith(QLatin1String("intr "))) {
            intrOut = line.mid(5).simplified().split(QLatin1Char(' '))
                          .first().toULongLong();
        }
    }
    return !coresOut.isEmpty();
}

double ProcfsCpuProvider::meanFreqGhzFromCpuinfo() const
{
    QFile file(m_root + QStringLiteral("/proc/cpuinfo"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return 0.0;
    }
    QTextStream in(&file);
    QString line;
    double sumMhz = 0.0;
    int count = 0;
    while (!(line = in.readLine()).isNull()) {
        if (line.startsWith(QLatin1String("cpu MHz"))) {
            const int colon = line.indexOf(QLatin1Char(':'));
            if (colon >= 0) {
                sumMhz += line.mid(colon + 1).trimmed().toDouble();
                ++count;
            }
        }
    }
    return count > 0 ? sumMhz / count / 1000.0 : 0.0;
}

namespace {

// First line of a small procfs file, or an empty string. readLine() rather
// than readAll(): procfs reports a size of zero.
QString readFirstLine(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return {};
    }
    return QString::fromLatin1(file.readLine()).trimmed();
}

} // namespace

void ProcfsCpuProvider::readSystemCounts(CpuSnapshot &snapshot) const
{
    // Processes: one numeric directory per PID. Threads are not listed at
    // the top level of /proc, so this counts processes only.
    int processes = 0;
    QDirIterator it(m_root + QStringLiteral("/proc"), QDir::Dirs | QDir::NoDotAndDotDot);
    while (it.hasNext()) {
        it.next();
        const QString name = it.fileName();
        if (!name.isEmpty() && name.front().isDigit()) {
            ++processes;
        }
    }
    snapshot.processCount = processes > 0 ? processes : -1;

    // "0.52 0.58 0.59 2/1234 5678": the denominator of the fourth field is
    // every scheduling entity on the system, which on Linux is every thread.
    const QStringList loadavg =
        readFirstLine(m_root + QStringLiteral("/proc/loadavg")).split(QLatin1Char(' '));
    if (loadavg.size() >= 4) {
        const int slash = loadavg.at(3).indexOf(QLatin1Char('/'));
        bool ok = false;
        const int threads = loadavg.at(3).mid(slash + 1).toInt(&ok);
        if (slash >= 0 && ok) {
            snapshot.threadCount = threads;
        }
    }

    // "allocated  free  max". Since 2.6 the kernel reports free as 0 and
    // counts only handles in use, but subtracting keeps older kernels right.
    const QStringList fileNr = readFirstLine(m_root + QStringLiteral("/proc/sys/fs/file-nr"))
                                   .simplified()
                                   .split(QLatin1Char(' '));
    if (fileNr.size() >= 2) {
        bool allocatedOk = false;
        bool freeOk = false;
        const qint64 allocated = fileNr.at(0).toLongLong(&allocatedOk);
        const qint64 unused = fileNr.at(1).toLongLong(&freeOk);
        if (allocatedOk && freeOk) {
            snapshot.openFiles = qMax<qint64>(0, allocated - unused);
        }
    }

    bool uptimeOk = false;
    const double uptime = readFirstLine(m_root + QStringLiteral("/proc/uptime"))
                              .section(QLatin1Char(' '), 0, 0)
                              .toDouble(&uptimeOk);
    if (uptimeOk) {
        snapshot.uptimeSeconds = uptime;
    }
}

CpuSnapshot ProcfsCpuProvider::sample()
{
    CpuSnapshot snapshot;

    QVector<CoreTimes> current;
    quint64 ctxt = 0, intr = 0;
    if (!parseStat(current, ctxt, intr)) {
        return snapshot;
    }

    snapshot.currentFreqGhz = meanFreqGhzFromCpuinfo();
    readSystemCounts(snapshot);

    snapshot.contextSwitches = ctxt;
    snapshot.interrupts = intr;
    // coresOut[0] is the aggregate line; the rest are per-core
    snapshot.coreCount = current.size() - 1;

    if (m_havePrevious && m_previous.size() == current.size()) {
        auto usageBetween = [](const CoreTimes &prev, const CoreTimes &cur) {
            const quint64 totalDelta = cur.total - prev.total;
            const quint64 idleDelta = cur.idle - prev.idle;
            if (totalDelta == 0) {
                return 0.0;
            }
            return 100.0 * (1.0 - static_cast<double>(idleDelta) / totalDelta);
        };

        snapshot.totalPercent = usageBetween(m_previous.first(), current.first());
        for (int i = 1; i < current.size(); ++i) {
            snapshot.perCorePercents.append(usageBetween(m_previous.at(i), current.at(i)));
        }
    } else {
        snapshot.perCorePercents.fill(0.0, snapshot.coreCount);
    }

    m_previous = current;
    m_havePrevious = true;
    return snapshot;
}
