#include "appidentity.h"

#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QSet>

#include <functional>

#include "../desktopfile.h"

namespace apps {

namespace {

// Programs that run something else: an Exec line starting with one of these
// says nothing about the process that ends up running, and indexing it
// would make every Python script "the app" whose launcher happens to be
// written in Python.
bool isLauncherProgram(const QString &program)
{
    static const QSet<QString> launchers = {
        QStringLiteral("sh"),     QStringLiteral("bash"),   QStringLiteral("zsh"),
        QStringLiteral("fish"),   QStringLiteral("env"),    QStringLiteral("python"),
        QStringLiteral("python3"), QStringLiteral("perl"),  QStringLiteral("ruby"),
        QStringLiteral("node"),   QStringLiteral("java"),   QStringLiteral("gjs"),
        QStringLiteral("flatpak"), QStringLiteral("bwrap"), QStringLiteral("wine"),
        QStringLiteral("mono"),   QStringLiteral("dotnet"), QStringLiteral("sudo"),
        QStringLiteral("pkexec"), QStringLiteral("electron"), QStringLiteral("xdg-open"),
        QStringLiteral("gtk-launch"), QStringLiteral("kioclient"), QStringLiteral("uwsm"),
        QStringLiteral("systemd-run"), QStringLiteral("steam"),
    };
    if (launchers.contains(program)) {
        return true;
    }
    // Versioned interpreters: python3.13, electron32.
    return program.startsWith(QLatin1String("python"))
        || program.startsWith(QLatin1String("electron"));
}

// The first word of an Exec value, quotes removed, after any leading
// "env VAR=value" prefix.
QString execProgram(const QString &exec)
{
    QStringList words;
    QString word;
    bool quoted = false;
    for (const QChar c : exec) {
        if (c == QLatin1Char('"')) {
            quoted = !quoted;
        } else if (c.isSpace() && !quoted) {
            if (!word.isEmpty()) {
                words.append(word);
                word.clear();
            }
        } else {
            word.append(c);
        }
    }
    if (!word.isEmpty()) {
        words.append(word);
    }
    int i = 0;
    if (i < words.size() && QFileInfo(words.at(i)).fileName() == QLatin1String("env")) {
        ++i;
        while (i < words.size() && words.at(i).contains(QLatin1Char('='))) {
            ++i;
        }
    }
    return i < words.size() ? QFileInfo(words.at(i)).fileName() : QString();
}

QString decodeUnitEscapes(const QString &value)
{
    QString out;
    out.reserve(value.size());
    for (int i = 0; i < value.size(); ++i) {
        if (value.at(i) == QLatin1Char('\\') && i + 3 < value.size()
            && value.at(i + 1) == QLatin1Char('x')) {
            bool ok = false;
            const int code = value.mid(i + 2, 2).toInt(&ok, 16);
            if (ok) {
                out.append(QChar(code));
                i += 3;
                continue;
            }
        }
        out.append(value.at(i));
    }
    return out;
}

} // namespace

QStringList DesktopIndex::defaultDirectories()
{
    QStringList dirs;
    QString dataHome = qEnvironmentVariable("XDG_DATA_HOME");
    if (dataHome.isEmpty()) {
        dataHome = QDir::homePath() + QStringLiteral("/.local/share");
    }
    dirs.append(dataHome + QStringLiteral("/applications"));
    QString dataDirs = qEnvironmentVariable("XDG_DATA_DIRS");
    if (dataDirs.isEmpty()) {
        dataDirs = QStringLiteral("/usr/local/share:/usr/share");
    }
    for (const QString &dir : dataDirs.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        dirs.append(dir + QStringLiteral("/applications"));
    }
    return dirs;
}

DesktopIndex DesktopIndex::load(const QStringList &directories)
{
    DesktopIndex index;
    QSet<QString> seen; // IDs already decided by a higher-precedence directory
    for (const QString &directory : directories) {
        const QDir base(directory);
        QStringList files;
        QDirIterator it(directory, {QStringLiteral("*.desktop")}, QDir::Files,
                        QDirIterator::Subdirectories | QDirIterator::FollowSymlinks);
        while (it.hasNext()) {
            files.append(it.next());
        }
        // Sorted, so which of two entries launching the same program wins
        // does not depend on readdir order.
        files.sort();
        for (const QString &path : std::as_const(files)) {
            QString id = base.relativeFilePath(path);
            id.chop(int(qstrlen(".desktop")));
            id.replace(QLatin1Char('/'), QLatin1Char('-'));
            if (seen.contains(id)) {
                continue;
            }
            seen.insert(id); // even if skipped below: it shadows lower dirs

            const DesktopFile file(path);
            if (!file.isValid()
                || file.value(QStringLiteral("Type")) != QLatin1String("Application")
                || file.boolValue(QStringLiteral("Hidden"), false)
                || file.boolValue(QStringLiteral("NoDisplay"), false)
                || file.boolValue(QStringLiteral("Terminal"), false)) {
                continue;
            }

            DesktopEntry entry;
            entry.id = id;
            entry.name = file.name().isEmpty() ? id : file.name();
            entry.icon = file.value(QStringLiteral("Icon"));
            index.m_entries.insert(id, entry);
            index.m_idByLowerId.insert(id.toLower(), id);

            const QString program = execProgram(file.value(QStringLiteral("Exec")));
            if (!program.isEmpty() && !isLauncherProgram(program)
                && !index.m_idByExecutable.contains(program)) {
                index.m_idByExecutable.insert(program, id);
            }
            const QString wmClass = file.value(QStringLiteral("StartupWMClass")).toLower();
            if (!wmClass.isEmpty() && !index.m_idByWmClass.contains(wmClass)) {
                index.m_idByWmClass.insert(wmClass, id);
            }
        }
    }
    return index;
}

const DesktopEntry *DesktopIndex::byId(const QString &id) const
{
    if (id.isEmpty()) {
        return nullptr;
    }
    auto it = m_entries.constFind(id);
    if (it == m_entries.cend()) {
        it = m_entries.constFind(m_idByLowerId.value(id.toLower()));
    }
    return it == m_entries.cend() ? nullptr : &*it;
}

const DesktopEntry *DesktopIndex::byExecutable(const QString &basename) const
{
    if (basename.isEmpty() || isLauncherProgram(basename)) {
        return nullptr;
    }
    // An entry named after the program beats one that merely launches it:
    // foot.desktop and foot-server.desktop both run "foot".
    if (const DesktopEntry *entry = byId(basename)) {
        return entry;
    }
    QString id = m_idByExecutable.value(basename);
    if (id.isEmpty()) {
        id = m_idByWmClass.value(basename.toLower());
    }
    return id.isEmpty() ? nullptr : byId(id);
}

QStringList unitApplicationIds(const QString &unit)
{
    if (!unit.startsWith(QLatin1String("app-"))) {
        return {};
    }
    QString rest = unit.mid(4);
    if (rest.endsWith(QLatin1String(".scope"))) {
        // app-[<launcher>-]<id>-<random>.scope
        rest.chop(6);
        const int dash = rest.lastIndexOf(QLatin1Char('-'));
        if (dash <= 0) {
            return {};
        }
        rest.truncate(dash);
    } else if (rest.endsWith(QLatin1String(".service"))) {
        // app-[<launcher>-]<id>[@<random>].service
        rest.chop(8);
        const int at = rest.indexOf(QLatin1Char('@'));
        if (at == 0) {
            return {};
        }
        if (at > 0) {
            rest.truncate(at);
        }
    } else {
        return {}; // app.slice, app-graphical.slice and the like
    }

    // The launcher prefix is optional and there is no telling it apart from
    // a dash inside the ID, so every split point is a candidate, the longest
    // (most specific) first. The escapes are decoded after splitting: an
    // escaped dash is part of the ID, never a separator.
    QStringList candidates;
    int from = 0;
    while (true) {
        candidates.append(decodeUnitEscapes(rest.mid(from)));
        const int dash = rest.indexOf(QLatin1Char('-'), from);
        if (dash < 0) {
            break;
        }
        from = dash + 1;
    }
    return candidates;
}

QString commandProgram(const QString &command)
{
    // cmdline arrives with its NULs turned into spaces, so a path with a
    // space in it is ambiguous; the first word is right for nearly all.
    const QString first = command.section(QLatin1Char(' '), 0, 0);
    return QFileInfo(first).fileName();
}

void assign(QVector<ProcessInfo> &processes, const DesktopIndex &index, uint ownUid)
{
    QHash<int, int> byPid; // pid -> position in `processes`
    byPid.reserve(processes.size());
    for (int i = 0; i < processes.size(); ++i) {
        processes[i].appId.clear();
        processes[i].appName.clear();
        processes[i].appIcon.clear();
        processes[i].isAppRoot = false;
        byPid.insert(processes.at(i).pid, i);
    }

    const auto eligible = [ownUid](const ProcessInfo &p) {
        return !p.isKernelThread && p.uid == ownUid;
    };

    // Each process's own evidence, before inheritance.
    struct Identity {
        QString id;
        QString name;
        QString icon;
        bool fromUnit = false;
    };
    QVector<Identity> own(processes.size());
    for (int i = 0; i < processes.size(); ++i) {
        const ProcessInfo &p = processes.at(i);
        if (!eligible(p)) {
            continue;
        }
        const QStringList unitIds = unitApplicationIds(p.cgroupUnit);
        if (!unitIds.isEmpty()) {
            const DesktopEntry *entry = nullptr;
            for (const QString &candidate : unitIds) {
                if ((entry = index.byId(candidate))) {
                    break;
                }
            }
            // An app unit with no entry behind it is still an app the session
            // launched; its ID is the best name there is.
            own[i] = entry ? Identity{entry->id, entry->name, entry->icon, true}
                           : Identity{unitIds.last(), unitIds.last(), QString(), true};
            continue;
        }
        const DesktopEntry *entry = nullptr;
        for (const QString &program :
             {QFileInfo(p.exe).fileName(), commandProgram(p.command)}) {
            if ((entry = index.byExecutable(program))) {
                break;
            }
        }
        if (entry) {
            own[i] = Identity{entry->id, entry->name, entry->icon, false};
        }
    }

    // Resolve inheritance with memoisation. -2 = not yet resolved, -1 = no
    // application, otherwise the position whose identity it carries.
    QVector<int> resolved(processes.size(), -2);
    const std::function<int(int, int)> resolve = [&](int i, int depth) -> int {
        if (resolved.at(i) != -2) {
            return resolved.at(i);
        }
        const ProcessInfo &p = processes.at(i);
        int result = -1;
        if (eligible(p)) {
            if (own.at(i).fromUnit) {
                result = i;
            } else {
                // Depth guard: a corrupt ppid chain must not recurse forever.
                const auto parent = byPid.constFind(p.ppid);
                const int fromParent = (parent != byPid.cend() && *parent != i && depth < 512)
                    ? resolve(*parent, depth + 1)
                    : -1;
                result = fromParent >= 0 ? fromParent : (own.at(i).id.isEmpty() ? -1 : i);
            }
        }
        resolved[i] = result;
        return result;
    };

    for (int i = 0; i < processes.size(); ++i) {
        const int source = resolve(i, 0);
        if (source < 0) {
            continue;
        }
        processes[i].appId = own.at(source).id;
        processes[i].appName = own.at(source).name;
        processes[i].appIcon = own.at(source).icon;
    }

    // The root of each application: a member whose parent is not in the same
    // application, the earliest-started if there are several (an app unit
    // can hold more than one top-level process).
    QHash<QString, int> roots;
    for (int i = 0; i < processes.size(); ++i) {
        const ProcessInfo &p = processes.at(i);
        if (p.appId.isEmpty()) {
            continue;
        }
        const auto parent = byPid.constFind(p.ppid);
        if (parent != byPid.cend() && processes.at(*parent).appId == p.appId) {
            continue;
        }
        const auto current = roots.constFind(p.appId);
        if (current == roots.cend()
            || std::make_pair(p.startTicks, p.pid)
                < std::make_pair(processes.at(*current).startTicks,
                                 processes.at(*current).pid)) {
            roots.insert(p.appId, i);
        }
    }
    for (const int i : std::as_const(roots)) {
        processes[i].isAppRoot = true;
    }
}

} // namespace apps
