#include "processcontrol.h"

#include <QCoreApplication>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

#include <cerrno>
#include <csignal>

namespace processcontrol {

Result send(int pid, Signal signal)
{
    if (pid <= 0) {
        return Result::Failed;
    }

    const int sig = signal == Signal::Kill ? SIGKILL : SIGTERM;
    if (::kill(static_cast<pid_t>(pid), sig) == 0) {
        return Result::Ok;
    }

    switch (errno) {
    case EPERM:
        return Result::NotPermitted;
    case ESRCH:
        return Result::NoSuchProcess;
    default:
        return Result::Failed;
    }
}

bool exists(int pid)
{
    if (pid <= 0) {
        return false;
    }
    // Signal 0 performs permission and existence checks without delivering
    // anything, so EPERM still means the process is alive.
    if (::kill(static_cast<pid_t>(pid), 0) == 0) {
        return true;
    }
    return errno == EPERM;
}

bool isZombie(int pid)
{
    QFile file(QStringLiteral("/proc/%1/stat").arg(pid));
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray stat = file.readAll();
    // The state field follows the last ')', since comm may contain parens.
    const int close = stat.lastIndexOf(')');
    if (close < 0 || close + 2 >= stat.size()) {
        return false;
    }
    return stat.at(close + 2) == 'Z';
}

QString signalName(Signal signal)
{
    return signal == Signal::Kill ? QStringLiteral("SIGKILL")
                                  : QStringLiteral("SIGTERM");
}

namespace {

// Runs as root under pkexec, so it treats its arguments as hostile and fails
// closed. It is a shell script rather than a helper binary of ours because
// root cannot read into a user's AppImage FUSE mount: whatever pkexec runs
// has to be on the host, and /bin/sh always is.
//
//   $1 pid, $2 expected start time (field 22 of /proc/PID/stat), $3 TERM|KILL
//
// The start time is re-read immediately before signalling, which defeats PID
// reuse between the click and the authentication. comm (field 2) may contain
// spaces and parentheses, so the fields are taken after the *last* ") ".
// A comm containing a newline makes `read` see a truncated line, the field
// count comes out wrong and the script refuses — which is the safe failure.
constexpr const char *kSignalScript = R"(
pid=$1; want=$2; sig=$3
case "$pid" in ''|*[!0-9]*) exit 3;; esac
[ "$pid" -gt 1 ] || exit 3
case "$want" in ''|*[!0-9]*) exit 3;; esac
case "$sig" in TERM|KILL) ;; *) exit 3;; esac
IFS= read -r stat < "/proc/$pid/stat" || exit 4
rest=${stat##*") "}
set -- $rest
[ $# -ge 20 ] || exit 4
shift 19
[ "$1" = "$want" ] || exit 5
kill -s "$sig" "$pid" || exit 6
)";

// pkexec's own exit statuses, from pkexec(1).
constexpr int kPkexecNotAuthorized = 126; // dismissed, or not authorized
constexpr int kPkexecFailed = 127;        // could not authenticate / error

QString pkexecPath()
{
    return QStandardPaths::findExecutable(QStringLiteral("pkexec"));
}

} // namespace

bool privilegedBackendAvailable()
{
    return !pkexecPath().isEmpty() && QFile::exists(QStringLiteral("/bin/sh"));
}

void sendPrivileged(int pid, Signal signal, quint64 startTicks,
                    QObject *context,
                    std::function<void(const PrivilegedOutcome &)> done)
{
    if (!privilegedBackendAvailable()) {
        PrivilegedOutcome outcome;
        outcome.message = QCoreApplication::translate("processcontrol", "pkexec was not found, so Qtmonitor cannot ask "
                             "for authorization. Install polkit to end other "
                             "users' processes.");
        done(outcome);
        return;
    }
    // Checked here as well as in the script: a refusal the GUI can explain
    // is better than a password prompt that ends in nothing.
    if (pid <= 1) {
        PrivilegedOutcome outcome;
        outcome.authorized = true;
        outcome.message = QCoreApplication::translate("processcontrol", "Process IDs 0 and 1 are not valid targets.");
        done(outcome);
        return;
    }

    auto *process = new QProcess(context);
    process->setProgram(pkexecPath());
    process->setArguments({
        QStringLiteral("/bin/sh"),
        QStringLiteral("-c"),
        QString::fromLatin1(kSignalScript),
        QStringLiteral("sh"),
        QString::number(pid),
        QString::number(startTicks),
        // A fixed word chosen from the enum, never a number from a caller.
        signal == Signal::Kill ? QStringLiteral("KILL") : QStringLiteral("TERM"),
    });
    process->setProcessChannelMode(QProcess::MergedChannels);

    QObject::connect(
        process, &QProcess::finished, process,
        [process, done, pid](int exitCode, QProcess::ExitStatus status) {
            process->deleteLater();
            PrivilegedOutcome outcome;
            if (status != QProcess::NormalExit) {
                outcome.message = QCoreApplication::translate("processcontrol", "The authorization helper crashed.");
                done(outcome);
                return;
            }
            outcome.authorized = true;
            switch (exitCode) {
            case 0:
                outcome.succeeded = true;
                break;
            case kPkexecNotAuthorized:
                // Dismissed or denied: not a failure to report.
                outcome.authorized = false;
                break;
            case kPkexecFailed:
                outcome.authorized = false;
                outcome.message = QCoreApplication::translate("processcontrol", "Authorization failed. Is a polkit "
                                     "authentication agent running?");
                break;
            case 3:
                outcome.message = QCoreApplication::translate("processcontrol", "The request was refused as malformed.");
                break;
            case 4:
                outcome.message = QCoreApplication::translate("processcontrol", "Process %1 no longer exists.").arg(pid);
                break;
            case 5:
                outcome.message = QCoreApplication::translate("processcontrol", "Process %1 is not the process that was "
                                     "selected — the PID has been reused. "
                                     "Nothing was signalled.")
                                      .arg(pid);
                break;
            default:
                outcome.message = QCoreApplication::translate("processcontrol", "Could not signal process %1.").arg(pid);
                break;
            }
            done(outcome);
        });
    QObject::connect(process, &QProcess::errorOccurred, process,
                     [process, done](QProcess::ProcessError error) {
                         if (error != QProcess::FailedToStart) {
                             return; // finished() reports the rest
                         }
                         process->deleteLater();
                         PrivilegedOutcome outcome;
                         outcome.message = QCoreApplication::translate("processcontrol", "pkexec could not be started.");
                         done(outcome);
                     });
    process->start();
}

QString describe(Result result)
{
    switch (result) {
    case Result::Ok:
        return QCoreApplication::translate("processcontrol", "Signal sent.");
    case Result::NotPermitted:
        return QCoreApplication::translate(
            "processcontrol",
            "Not permitted — this process belongs to another user.");
    case Result::NoSuchProcess:
        return QCoreApplication::translate("processcontrol",
                                           "The process has already exited.");
    case Result::Failed:
        break;
    }
    return QCoreApplication::translate("processcontrol",
                                       "Could not signal the process.");
}

} // namespace processcontrol
