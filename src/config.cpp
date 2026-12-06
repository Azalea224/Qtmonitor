#include "config.h"

#include <QFile>
#include <QStandardPaths>
#include <QTextStream>

namespace config {

namespace {

constexpr const char *kMigratedKey = "Meta/migratedFromKConfig";

// The keys worth carrying over, all in KConfig's [General] group. Plain
// text values, so a line-by-line read is exact; KConfig's escaping only
// matters for the byte arrays this deliberately skips.
constexpr const char *kGeneralKeys[] = {
    "pollIntervalMsec",
    "temperatureUnit",
    "theme",
    "showKernelThreads",
};

} // namespace

bool migrateFromKConfig(const QString &kconfigPath, QSettings &target)
{
    if (target.value(QLatin1String(kMigratedKey), false).toBool()) {
        return false;
    }
    // Marked first, so a file that fails to parse is not retried forever.
    target.setValue(QLatin1String(kMigratedKey), true);

    QFile file(kconfigPath);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }

    bool copied = false;
    QString group;
    QTextStream in(&file);
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#'))) {
            continue;
        }
        if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
            group = line.mid(1, line.size() - 2);
            continue;
        }
        if (group != QLatin1String("General")) {
            continue;
        }
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq <= 0) {
            continue;
        }
        // KConfig may append a "[$e]"-style flag to the key; drop it.
        QString key = line.left(eq).trimmed();
        const int flag = key.indexOf(QLatin1Char('['));
        if (flag > 0) {
            key.truncate(flag);
        }
        for (const char *wanted : kGeneralKeys) {
            if (key == QLatin1String(wanted)) {
                const QString settingsKey = QStringLiteral("General/") + key;
                if (!target.contains(settingsKey)) {
                    target.setValue(settingsKey, line.mid(eq + 1).trimmed());
                    copied = true;
                }
            }
        }
    }
    target.sync();
    return copied;
}

QSettings &store()
{
    static QSettings *settings = [] {
        auto *s = new QSettings(QStringLiteral("qtmonitor"), QStringLiteral("qtmonitor"));
        const QString legacy =
            QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation)
            + QStringLiteral("/qtmonitorrc");
        migrateFromKConfig(legacy, *s);
        return s;
    }();
    return *settings;
}

} // namespace config
