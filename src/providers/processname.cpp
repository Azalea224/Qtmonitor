#include "processname.h"

#include <QFile>
#include <QList>

namespace processname {

namespace {

// How many arguments after argv[0] may be the script an interpreter runs:
// "/bin/sh -e /path/to/script" puts it third.
constexpr int kScriptArguments = 2;

void add(QVector<QByteArray> &names, const QByteArray &name)
{
    // Nothing shorter than the limit can be what a cut name was cut from. A
    // name of exactly that length is kept: it says the name was not cut.
    if (name.size() >= kCommLength && !names.contains(name)) {
        names.append(name);
    }
}

void addBaseNames(QVector<QByteArray> &names, const QByteArray &path)
{
    add(names, path.mid(path.lastIndexOf('/') + 1));
    add(names, path.mid(qMax(path.lastIndexOf('/'), path.lastIndexOf('\\')) + 1));
}

} // namespace

QVector<QByteArray> candidates(const QByteArray &cmdline, const QString &exe)
{
    QVector<QByteArray> names;

    QByteArray executable = QFile::encodeName(exe);
    // What the kernel appends once the file has been replaced on disk, as
    // after an update.
    if (executable.endsWith(" (deleted)")) {
        executable.chop(10);
    }
    addBaseNames(names, executable);

    const QList<QByteArray> arguments = cmdline.split('\0');
    if (arguments.isEmpty()) {
        return names;
    }
    const QByteArray &first = arguments.first();
    // The first word ahead of the whole of argv[0]: the other way round,
    // "systemd-userwork: waiting..." would be taken for the name. A name
    // that has spaces in it is still found whenever its first word alone
    // fits in what the kernel kept, since that word then continues nothing.
    const int space = first.indexOf(' ');
    if (space > 0) {
        QByteArray word = first.left(space);
        if (word.endsWith(':')) {
            word.chop(1);
        }
        addBaseNames(names, word);
    }
    addBaseNames(names, first);
    for (int i = 1; i < arguments.size() && i <= kScriptArguments; ++i) {
        addBaseNames(names, arguments.at(i));
    }
    return names;
}

QString full(const QByteArray &comm, const QVector<QByteArray> &candidates)
{
    if (comm.size() != kCommLength) {
        return QString::fromLocal8Bit(comm);
    }
    // What the kernel does: the name's first 15 bytes.
    for (const QByteArray &candidate : candidates) {
        if (candidate == comm) {
            // The whole name, which only happens to be this long.
            return QString::fromLocal8Bit(comm);
        }
        if (candidate.startsWith(comm)) {
            return QString::fromLocal8Bit(candidate);
        }
    }
    // What Android does: an app keeps the last 15 bytes of its package name
    // ("gle.android.gms"), a HAL service 15 from the middle of its file name
    // ("allocator@4.0-s"). Waydroid's processes are listed beside the host's.
    for (const QByteArray &candidate : candidates) {
        if (candidate.size() > comm.size() && candidate.contains(comm)) {
            return QString::fromLocal8Bit(candidate);
        }
    }
    return QString::fromLocal8Bit(comm);
}

} // namespace processname
