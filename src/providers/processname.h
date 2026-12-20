#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

// A process's name, past the kernel's limit.
//
// The kernel keeps 15 bytes of it (TASK_COMM_LEN less the terminator), so
// /proc lists "fossilize_replay" as "fossilize_repla" and "Plex Media Server"
// as "Plex Media Serv". The rest is usually still there to read: in the path
// of the executable, or in the arguments the process was started with.
//
// Free functions over bytes already read, so the tests need no /proc.
namespace processname {

// The longest name /proc/PID/stat can hold.
constexpr int kCommLength = 15;

// Base names the process may go by in full, most trustworthy first:
//
//  - its executable (`exe`, the /proc/PID/exe target; empty when it cannot
//    be read, as for another user's process);
//  - the first word of argv[0], for a process that rewrote its arguments
//    into one line ("systemd-userwork: waiting...", Chromium's children);
//  - argv[0], whole, which is what covers a name with spaces in it;
//  - the next two arguments, for a script the kernel named after its file
//    while argv[0] is the interpreter.
//
// `cmdline` is /proc/PID/cmdline as read, NUL-separated. A path is cut at
// its last "/" and also at its last "\", which is what a Windows program
// under Wine has.
QVector<QByteArray> candidates(const QByteArray &cmdline, const QString &exe);

// `comm` as text, or the candidate it was cut from when `comm` is exactly as
// long as the kernel allows and so may have been cut. A name that fits is
// never replaced. A cut one is replaced by the first candidate that starts
// with all 15 of its bytes, unless an earlier candidate is those 15 bytes
// and nothing more; failing that, by the first that has them anywhere in
// it, which is how Android cuts (an app keeps the end of its package name,
// "com.google.android.gms" as "gle.android.gms"). A process that named
// itself something else (prctl) keeps that name.
QString full(const QByteArray &comm, const QVector<QByteArray> &candidates);

} // namespace processname
