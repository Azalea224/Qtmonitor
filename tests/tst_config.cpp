// Tests for the settings migration and the .desktop file reader/writer.
//
// Both replaced KDE Frameworks classes (KConfig, KDesktopFile) and both touch
// files the user owns: the old preferences, and hand-edited autostart
// entries. The cases pin down what must survive the trip.

#include <QFile>
#include <QLocale>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include "config.h"
#include "desktopfile.h"

namespace {

bool writeFile(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    return file.write(contents) == contents.size();
}

QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

} // namespace

class TestConfig : public QObject
{
    Q_OBJECT

private slots:
    void migrationCopiesGeneralScalars();
    void migrationRunsOnce();
    void migrationKeepsExistingValues();
    void migrationWithoutOldFileStillMarksDone();

    void desktopFileReadsEscapesAndLists();
    void desktopFileLocalizesName();
    void desktopFileEditPreservesOtherLines();
    void desktopFileAddsMissingKeyInsideGroup();
};

// --------------------------------------------------------------- migration

void TestConfig::migrationCopiesGeneralScalars()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString old = dir.filePath(QStringLiteral("qtmonitorrc"));
    QVERIFY(writeFile(old, "[General]\n"
                           "pollIntervalMsec=500\n"
                           "theme[$e]=dark\n"
                           "showKernelThreads=true\n"
                           "unrelatedKey=1\n"
                           "\n"
                           "[MainWindow]\n"
                           "geometry=\\x01\\xd9\\xd0\\xcb\n"));

    QSettings target(dir.filePath(QStringLiteral("new.conf")), QSettings::IniFormat);
    QVERIFY(config::migrateFromKConfig(old, target));

    QCOMPARE(target.value(QStringLiteral("General/pollIntervalMsec")).toInt(), 500);
    // KConfig's "[$e]" flag is not part of the key.
    QCOMPARE(target.value(QStringLiteral("General/theme")).toString(),
             QStringLiteral("dark"));
    QCOMPARE(target.value(QStringLiteral("General/showKernelThreads")).toBool(), true);
    QVERIFY(!target.contains(QStringLiteral("General/unrelatedKey")));
    // KConfig's byte escapes are not QSettings' — a default window beats a
    // garbled one.
    QVERIFY(!target.contains(QStringLiteral("MainWindow/geometry")));
}

void TestConfig::migrationRunsOnce()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString old = dir.filePath(QStringLiteral("qtmonitorrc"));
    QVERIFY(writeFile(old, "[General]\npollIntervalMsec=500\n"));

    QSettings target(dir.filePath(QStringLiteral("new.conf")), QSettings::IniFormat);
    QVERIFY(config::migrateFromKConfig(old, target));

    // A preference changed after migrating must not be reverted by a later
    // start that finds the old file still there.
    target.setValue(QStringLiteral("General/pollIntervalMsec"), 2000);
    QVERIFY(!config::migrateFromKConfig(old, target));
    QCOMPARE(target.value(QStringLiteral("General/pollIntervalMsec")).toInt(), 2000);
}

void TestConfig::migrationKeepsExistingValues()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString old = dir.filePath(QStringLiteral("qtmonitorrc"));
    QVERIFY(writeFile(old, "[General]\ntheme=dark\ntemperatureUnit=fahrenheit\n"));

    QSettings target(dir.filePath(QStringLiteral("new.conf")), QSettings::IniFormat);
    target.setValue(QStringLiteral("General/theme"), QStringLiteral("light"));
    QVERIFY(config::migrateFromKConfig(old, target));
    QCOMPARE(target.value(QStringLiteral("General/theme")).toString(),
             QStringLiteral("light"));
    QCOMPARE(target.value(QStringLiteral("General/temperatureUnit")).toString(),
             QStringLiteral("fahrenheit"));
}

void TestConfig::migrationWithoutOldFileStillMarksDone()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString old = dir.filePath(QStringLiteral("qtmonitorrc"));

    QSettings target(dir.filePath(QStringLiteral("new.conf")), QSettings::IniFormat);
    QVERIFY(!config::migrateFromKConfig(old, target));

    // An old file appearing later (a restored backup, say) is not imported
    // over preferences the user has been setting since.
    QVERIFY(writeFile(old, "[General]\ntheme=dark\n"));
    QVERIFY(!config::migrateFromKConfig(old, target));
    QVERIFY(!target.contains(QStringLiteral("General/theme")));
}

// ------------------------------------------------------------- DesktopFile

void TestConfig::desktopFileReadsEscapesAndLists()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("app.desktop"));
    QVERIFY(writeFile(path, "# comment\n"
                            "[Desktop Entry]\n"
                            "Type=Application\n"
                            "Name=Two\\sWords\n"
                            "Exec=app --flag\n"
                            "Categories=System;Monitor;;\n"
                            "Hidden=true\n"
                            "\n"
                            "[Desktop Action new]\n"
                            "Name=Not this one\n"));

    const DesktopFile file(path);
    QVERIFY(file.isValid());
    QCOMPARE(file.value(QStringLiteral("Name")), QStringLiteral("Two Words"));
    QCOMPARE(file.listValue(QStringLiteral("Categories")),
             (QStringList{QStringLiteral("System"), QStringLiteral("Monitor")}));
    QVERIFY(file.boolValue(QStringLiteral("Hidden"), false));
    QVERIFY(!file.boolValue(QStringLiteral("NoDisplay"), false));
    QVERIFY(!file.hasKey(QStringLiteral("Icon")));
    QCOMPARE(file.value(QStringLiteral("Icon"), QStringLiteral("fallback")),
             QStringLiteral("fallback"));
}

void TestConfig::desktopFileLocalizesName()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("app.desktop"));
    QVERIFY(writeFile(path, "[Desktop Entry]\n"
                            "Name=Monitor\n"
                            "Name[de]=Überwachung\n"
                            "Name[pt_BR]=Monitor BR\n"));

    const QLocale saved;
    QLocale::setDefault(QLocale(QStringLiteral("de_DE")));
    QCOMPARE(DesktopFile(path).name(), QStringLiteral("Überwachung"));
    QLocale::setDefault(QLocale(QStringLiteral("pt_BR")));
    QCOMPARE(DesktopFile(path).name(), QStringLiteral("Monitor BR"));
    QLocale::setDefault(QLocale(QStringLiteral("fr_FR")));
    QCOMPARE(DesktopFile(path).name(), QStringLiteral("Monitor"));
    QLocale::setDefault(saved);
}

void TestConfig::desktopFileEditPreservesOtherLines()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("app.desktop"));
    const QByteArray original = "# hand-edited\n"
                                "[Desktop Entry]\n"
                                "Name=App\n"
                                "X-GNOME-Autostart-enabled=true\n"
                                "Exec=app\n"
                                "\n"
                                "[Desktop Action x]\n"
                                "Name=X\n";
    QVERIFY(writeFile(path, original));

    DesktopFile file(path);
    file.setBoolValue(QStringLiteral("X-GNOME-Autostart-enabled"), false);
    QCOMPARE(file.save(), QString());

    QByteArray expected = original;
    expected.replace("X-GNOME-Autostart-enabled=true", "X-GNOME-Autostart-enabled=false");
    QCOMPARE(readFile(path), expected);
}

void TestConfig::desktopFileAddsMissingKeyInsideGroup()
{
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("app.desktop"));
    QVERIFY(writeFile(path, "[Desktop Entry]\n"
                            "Name=App\n"
                            "\n"
                            "[Desktop Action x]\n"
                            "Name=X\n"));

    DesktopFile file(path);
    file.setBoolValue(QStringLiteral("Hidden"), true);
    QCOMPARE(file.save(), QString());

    // Inside [Desktop Entry], before the blank separator — not appended to
    // the end of the file, where it would belong to the action group.
    QCOMPARE(readFile(path), QByteArray("[Desktop Entry]\n"
                                        "Name=App\n"
                                        "Hidden=true\n"
                                        "\n"
                                        "[Desktop Action x]\n"
                                        "Name=X\n"));
    QVERIFY(DesktopFile(path).boolValue(QStringLiteral("Hidden"), false));
}

QTEST_GUILESS_MAIN(TestConfig)
#include "tst_config.moc"
