#pragma once

#include <QHash>
#include <QString>
#include <QVector>

#include <memory>

struct ProcessInfo {
    int pid = 0;
    int ppid = 0;
    // comm, without the surrounding parens, completed past the kernel's 15
    // bytes where the exe or the arguments continue it (processname.h).
    QString name;
    QString command; // full cmdline, empty for kernel threads
    QString user;    // resolved from the owning uid
    uint uid = 0;
    // Share of total CPU capacity, Task Manager style: one saturated thread
    // on a 32-thread machine reads ~3%, not 100%.
    double cpuPercent = 0.0;
    quint64 rssBytes = 0;
    QChar state; // R running, S sleeping, D uninterruptible, Z zombie, ...
    int nice = 0;
    int threads = 0;
    // /proc/PID/stat field 22. Combined with the pid this identifies a
    // process exactly, which the privileged pkexec script relies on to detect PID
    // reuse before signalling anything.
    quint64 startTicks = 0;
    quint64 diskReadBytesPerSec = 0;
    quint64 diskWriteBytesPerSec = 0;
    // /proc/PID/io is only readable for our own processes (or as root), so
    // the disk columns are legitimately unknown for other users' processes.
    bool ioAccessible = false;
    bool isKernelThread = false;
    // Resident pages shared with other processes (file-backed and shmem),
    // /proc/PID/statm field 3.
    quint64 sharedBytes = 0;
    // The sampler fills these from the GPU backends; negative means "not
    // measured".
    double gpuComputePercent = -1.0;
    double gpuVideoPercent = -1.0;
    qint64 gpuMemoryBytes = -1;

    // Identity evidence for apps::assign: the /proc/PID/exe target (empty
    // when it cannot be read) and the last component of the cgroup v2 path
    // ("app-firefox-1234.scope").
    QString exe;
    QString cgroupUnit;
    // Set by apps::assign. Empty appId: not part of any application.
    QString appId;
    QString appName;
    QString appIcon;
    // The application's top process: what Stop signals and what the
    // inspector calls the main process.
    bool isAppRoot = false;
};

namespace apps {
class DesktopIndex;
}

struct ProcessSnapshot {
    QVector<ProcessInfo> processes; // ascending by pid
    int kernelThreadCount = 0;
    // Memory in use system-wide (MemTotal - MemAvailable) as of this tick:
    // the figure the Performance view shows, filled in by the sampler from
    // the same reading. The process views put it in their Memory heading,
    // because no sum over processes can equal it: resident sizes count every
    // shared page once per process, and leave out what the kernel holds.
    // 0 when unknown.
    quint64 memUsedBytes = 0;
};

// Abstract process table source.
class IProcessProvider
{
public:
    virtual ~IProcessProvider() = default;
    virtual bool isAvailable() const = 0;
    virtual ProcessSnapshot sample() = 0;
};

// Default provider: walks /proc/[0-9]* each tick. CPU and disk figures are
// deltas against the previous sample, so the first sample reports zeroes.
class ProcfsProcessProvider final : public IProcessProvider
{
public:
    ProcfsProcessProvider();
    ~ProcfsProcessProvider() override;

    bool isAvailable() const override;
    ProcessSnapshot sample() override;

private:
    // Per-process counters carried between samples to derive rates.
    struct PrevCounters {
        quint64 cpuTicks = 0;
        quint64 readBytes = 0;
        quint64 writeBytes = 0;
        quint64 startTicks = 0; // guards against PID reuse
    };

    // Read once and reused; keyed by pid, validated by startTicks. The owner
    // is fixed for our purposes, and the cmdline read here only has to say
    // whether there is one (a kernel thread has none): the one shown comes
    // from CachedIdentity, which follows an exec.
    struct CachedStatics {
        QString command;
        QString user;
        uint uid = 0;
        bool isKernelThread = false;
        quint64 startTicks = 0;
    };

    // exe, arguments and cgroup can all change just after a process starts:
    // a fork execs its real program, and a launcher moves the new process
    // into its app scope. So they are re-read for a process's first few
    // samples before being trusted for its lifetime.
    struct CachedIdentity {
        QString exe;
        QString cgroupUnit;
        // The command line as of the same read, and what it and the exe
        // offer as the process's full name (see processname.h).
        QString command;
        QVector<QByteArray> nameCandidates;
        quint64 startTicks = 0;
        int reads = 0;
    };
    static constexpr int kIdentityReads = 3;

    // Returned by value: a pointer into the hash would dangle the moment a
    // later insert rehashes it.
    CachedStatics staticsFor(int pid, quint64 startTicks);
    CachedIdentity identityFor(int pid, quint64 startTicks);
    QString userNameFor(uint uid);

    QHash<int, PrevCounters> m_previous;
    QHash<int, CachedStatics> m_statics;
    QHash<int, CachedIdentity> m_identities;
    // The desktop entries apps are matched against, read on first use.
    std::unique_ptr<apps::DesktopIndex> m_desktopIndex;
    QHash<uint, QString> m_userNames;
    quint64 m_previousTotalTicks = 0;
    bool m_havePrevious = false;
    qint64 m_previousSampleMsec = 0;
};
