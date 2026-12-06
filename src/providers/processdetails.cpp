#include "processdetails.h"

#include <QFile>
#include <QFileInfo>

namespace procdetails {

namespace {

QByteArray readSmall(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    return file.read(64 * 1024);
}

qint64 bootTime(const QString &root)
{
    const QByteArray stat = readSmall(root + QStringLiteral("/proc/stat"));
    for (const QByteArray &line : stat.split('\n')) {
        if (line.startsWith("btime ")) {
            bool ok = false;
            const qint64 value = line.mid(6).trimmed().toLongLong(&ok);
            return ok ? value : -1;
        }
    }
    return -1;
}

} // namespace

Details read(const QString &root, int pid, quint64 startTicks, long clockTicksPerSecond)
{
    Details details;
    const QString base = root + QStringLiteral("/proc/") + QString::number(pid);

    // readlink on cwd fails with EACCES for another user's process.
    const QFileInfo cwd(base + QStringLiteral("/cwd"));
    if (cwd.isSymLink()) {
        details.cwd = cwd.symLinkTarget();
        details.cwdReadable = !details.cwd.isEmpty();
    }

    bool scoreOk = false;
    bool adjOk = false;
    details.oomScore = readSmall(base + QStringLiteral("/oom_score")).trimmed().toInt(&scoreOk);
    details.oomScoreAdj =
        readSmall(base + QStringLiteral("/oom_score_adj")).trimmed().toInt(&adjOk);
    details.oomReadable = scoreOk && adjOk;

    // cgroup v2 has a single "0::/path" line.
    for (const QByteArray &line : readSmall(base + QStringLiteral("/cgroup")).split('\n')) {
        if (line.startsWith("0::")) {
            details.cgroupPath = QString::fromUtf8(line.mid(3)).trimmed();
            break;
        }
    }

    const qint64 boot = bootTime(root);
    if (boot >= 0 && clockTicksPerSecond > 0) {
        details.startedSecsSinceEpoch = boot + qint64(startTicks / quint64(clockTicksPerSecond));
    }
    return details;
}

} // namespace procdetails
