#pragma once

#include <QString>

// The few per-process facts only the application inspector shows, read for
// one process on demand rather than for every process on every tick.
//
// Most of /proc/PID is unreadable for another user's process; each field
// says whether it was readable, so the inspector can show "—" with a reason
// instead of a misleading empty value.
namespace procdetails {

struct Details {
    QString cwd;
    bool cwdReadable = false;
    int oomScore = 0;
    int oomScoreAdj = 0;
    bool oomReadable = false;
    QString cgroupPath; // the cgroup v2 path, e.g. /user.slice/.../app-x.scope
    // Seconds since the epoch, from the boot time in /proc/stat and the
    // process's start ticks; -1 when the boot time cannot be read.
    qint64 startedSecsSinceEpoch = -1;
};

// `root` is prepended to every path, as in the providers.
Details read(const QString &root, int pid, quint64 startTicks, long clockTicksPerSecond);

} // namespace procdetails
