#include <QApplication>
#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QIcon>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include "config.h"
#include "mainwindow.h"
#include "settings.h"

namespace {

// Inside the AppImage, the platform theme the desktop asks for usually cannot
// load. The AppImage carries its own Qt, and the only theme plugin it ships
// is xdgdesktopportal: a host plugin (qtengine, KDE's, lxqt's) links the
// system's Qt, so loading it would put two Qt copies in one process. Qt then
// falls back to the bare generic theme, which ignores the desktop's dark/light
// preference. Asking for the portal theme instead keeps that preference, the
// accent colour and the portal's file dialogs.
//
// Outside the AppImage nothing changes: the Arch package uses the
// system Qt and loads whatever theme is set. Must run before QApplication.
void preferBundledPlatformTheme()
{
    if (qEnvironmentVariableIsEmpty("APPIMAGE")) {
        return;
    }
    // The keys the bundled plugin answers to.
    static const QStringList bundled = {QStringLiteral("xdgdesktopportal"),
                                        QStringLiteral("flatpak"), QStringLiteral("snap")};
    const QString requested = qEnvironmentVariable("QT_QPA_PLATFORMTHEME");
    if (bundled.contains(requested)) {
        return;
    }
    // usr/bin/qtmonitor → usr/plugins, as usr/bin/qt.conf says.
    const QString exe = QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget();
    const QString plugin = QFileInfo(exe).dir().filePath(
        QStringLiteral("../plugins/platformthemes/libqxdgdesktopportal.so"));
    if (!QFileInfo::exists(plugin)) {
        return;
    }
    qputenv("QT_QPA_PLATFORMTHEME", "xdgdesktopportal");
}

} // namespace

int main(int argc, char *argv[])
{
    preferBundledPlatformTheme();
    QApplication app(argc, argv);

    QCoreApplication::setOrganizationName(QStringLiteral("qtmonitor"));
    QCoreApplication::setApplicationName(QStringLiteral("qtmonitor"));
    QCoreApplication::setApplicationVersion(QStringLiteral(QTMONITOR_VERSION));

    // Names the window to the desktop, by two different mechanisms.
    //
    // On Wayland this becomes the xdg-toplevel app_id verbatim, so it has to
    // be the desktop entry's basename for a taskbar to pair the window with
    // its launcher. On X11 it is ignored: Qt builds WM_CLASS from
    // applicationName above, which is why the desktop entry also carries
    // StartupWMClass=qtmonitor.
    QGuiApplication::setDesktopFileName(QStringLiteral("org.qtmonitor.app"));

    // Two catalogs, both installed before any widget is built so no string is
    // constructed in the wrong language. Qt's own comes first so that ours
    // wins on the rare key they share.
    //
    // qtbase carries the text Qt draws itself — the buttons in QMessageBox and
    // QDialogButtonBox are Qt's strings, not ours, and stay English without
    // it. Both loads are allowed to fail: a locale with no catalog is the
    // normal case, and English is the correct result.
    QTranslator qtTranslator;
    if (qtTranslator.load(QLocale(), QStringLiteral("qtbase"), QStringLiteral("_"),
                          QLibraryInfo::path(QLibraryInfo::TranslationsPath))) {
        QCoreApplication::installTranslator(&qtTranslator);
    }

    QTranslator appTranslator;
    if (appTranslator.load(QLocale(), QStringLiteral("qtmonitor"),
                           QStringLiteral("_"), QStringLiteral(":/i18n"))) {
        QCoreApplication::installTranslator(&appTranslator);
    }

    // --help and --version, answered before any window is built. Packaging
    // checks the second against packaging/version.sh.
    QCommandLineParser parser;
    parser.setApplicationDescription(
        QCoreApplication::translate("main", "A resource and task monitor for Linux"));
    parser.addHelpOption();
    parser.addVersionOption();
    parser.process(app);

    // A light/dark override, if the user set one, has to be in place before the
    // first widget is built or the window paints twice on startup.
    Settings::instance().applyTheme();

    // Respect the DE's active icon theme; fall back to our bundled icon so the
    // app never renders with a missing icon on minimal themes.
    const QIcon fallback(QStringLiteral(":/icons/qtmonitor.svg"));
    QApplication::setWindowIcon(QIcon::fromTheme(QStringLiteral("qtmonitor"), fallback));

    int status = 0;
    {
        MainWindow window;
        window.show();
        status = app.exec();
    } // views save their state as they are destroyed, after the event loop

    // The settings store lives for the whole process and is never destroyed,
    // so what was written after the event loop stopped must be flushed here.
    config::store().sync();
    return status;
}
