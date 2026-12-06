#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

#include "processprovider.h"

// Which running processes are applications, and which application each one
// belongs to. Used by the Apps view to split the process list into "Apps"
// (one row per application, its processes underneath) and "Processes"
// (everything else).
//
// ppid is the backbone and the cgroup is identity, not structure (see
// DEVNOTES, "Settled: the Details tab"):
//
// - A process in an `app-*` systemd unit belongs to that application. The
//   unit name carries the desktop-file ID, so this is the strongest evidence
//   there is. Only `app-*` units count: on a wlroots session the compositor's
//   own service also holds every program it launched (Firefox among them),
//   and treating that service as an identity would merge them all.
// - Otherwise a process belongs to its parent's application, if the parent
//   has one: a terminal's shell and whatever runs in it stay with the
//   terminal, a browser's content processes with the browser.
// - Otherwise a process whose executable matches a visible .desktop entry
//   starts an application of its own.
//
// Only the current user's processes can be applications; nothing a system
// service or another user runs is "an app you have open".
namespace apps {

struct DesktopEntry {
    QString id;   // "org.mozilla.firefox", the file name without .desktop
    QString name; // localised Name
    QString icon; // Icon, a theme name or an absolute path
};

// The visible application entries on this system, looked up by desktop-file
// ID or by the executable they launch.
class DesktopIndex
{
public:
    // $XDG_DATA_HOME/applications, then each $XDG_DATA_DIRS/applications,
    // in precedence order.
    static QStringList defaultDirectories();

    // Reads every .desktop file under `directories` (recursively; a file in
    // a subdirectory gets the "sub-name" ID the spec gives it). The first
    // directory holding an ID wins. Entries that are hidden, NoDisplay, not
    // Type=Application, or meant to run in a terminal are skipped: none of
    // them is something a user would recognise as an open app.
    static DesktopIndex load(const QStringList &directories);

    const DesktopEntry *byId(const QString &id) const;
    // An entry whose ID or Exec program (or StartupWMClass) is `basename`.
    const DesktopEntry *byExecutable(const QString &basename) const;

    bool isEmpty() const { return m_entries.isEmpty(); }

private:
    QHash<QString, DesktopEntry> m_entries;   // by ID
    QHash<QString, QString> m_idByLowerId;    // case-insensitive ID lookup
    QHash<QString, QString> m_idByExecutable; // Exec program basename
    QHash<QString, QString> m_idByWmClass;    // StartupWMClass, lower-cased
};

// Candidate application IDs named by a systemd unit, most specific first:
// "app-gnome-org.gnome.Nautilus-1234.scope" gives
// {"gnome-org.gnome.Nautilus", "org.gnome.Nautilus"}. Empty for any unit that
// is not an application unit. Escapes (\x2d) are decoded.
QStringList unitApplicationIds(const QString &unit);

// The program a command line runs: the basename of its first word.
QString commandProgram(const QString &command);

// Sets appId, appName, appIcon and isAppRoot on every process in
// `processes`. Processes of other users and kernel threads are left with
// no application.
void assign(QVector<ProcessInfo> &processes, const DesktopIndex &index, uint ownUid);

} // namespace apps
