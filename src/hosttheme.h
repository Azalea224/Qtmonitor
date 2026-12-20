#pragma once

#include <QFont>
#include <QPalette>
#include <QString>
#include <QStringList>

#include <optional>

// The desktop's Qt theme settings, read without the plugin that owns them.
//
// qt5ct, qt6ct and qtengine are platform theme plugins: QT_QPA_PLATFORMTHEME
// names one and Qt loads it. The AppImage cannot. Those plugins link the
// system's Qt, and the AppImage carries its own, so loading one would put two
// Qt copies in one process. What the plugins would have applied is all in
// their configuration files, though, and those are plain data: this reads
// them and hands back the palette, fonts and icon theme for Settings to
// apply. The widget style they name (Darkly, Kvantum, Breeze) is itself a
// plugin of the system's Qt and stays out of reach; it is reported, not
// applied.
//
// Nothing here is used outside the AppImage, where the real plugin loads.
// Every path comes from an Environment, so the tests run against a temporary
// directory.
namespace hosttheme {

enum class Source {
    Qt5ct,
    Qt6ct,
    QtEngine,
};

// "qt5ct", "qt6ct", "qtengine": the tool's name, which is also its
// QT_QPA_PLATFORMTHEME key and the value Settings stores.
QString key(Source source);
std::optional<Source> sourceFromKey(const QString &key);

// Where the tools look for their files.
struct Environment {
    QString home;           // $HOME
    QString configHome;     // $XDG_CONFIG_HOME; empty means home + "/.config"
    QStringList configDirs; // $XDG_CONFIG_DIRS, by default /etc/xdg
    QString qtengineConfig; // $QTENGINE_CONFIG; empty when unset

    static Environment current();
};

struct Theme {
    QString configFile; // the file all of this was read from
    // Unset when the tool is told to leave that part to the desktop (qt6ct
    // with "custom_palette=false") or its file cannot be read.
    std::optional<QPalette> palette;
    std::optional<QFont> font;
    std::optional<QFont> fixedFont;
    QString iconTheme; // empty: not set
    // The widget style the tool asks for. Not something this app can load
    // unless Qt itself ships it; kept so the settings dialog can say so.
    QString style;
};

// The tool's configuration file: the first that exists of the places the
// tool itself looks in, or an empty string.
QString configFile(Source source, const Environment &environment);

// Reads the tool's settings; nothing when it has no configuration file.
// `base` supplies every palette role the tool's colour scheme does not set.
std::optional<Theme> load(Source source, const Environment &environment,
                          const QPalette &base);

// A KDE colour scheme (*.colors, what qtengine's "colorScheme" points at) as
// the palette KColorScheme::createApplicationPalette() builds from it. The
// arithmetic is a reimplementation of KColorScheme's and KColorUtils', since
// this app links no KDE library. Only the file itself is read: KConfig would
// also fall back to kdeglobals for keys the scheme leaves out, which a
// complete scheme never needs.
std::optional<QPalette> kdeColorScheme(const QString &path, const QPalette &base);

// A qt5ct/qt6ct colour scheme: "[ColorScheme]" with active_colors,
// inactive_colors and disabled_colors, one colour per QPalette role in enum
// order. Schemes written before PlaceholderText (20 colours) and before
// Accent (21) are completed the way the tools complete them.
std::optional<QPalette> qtctColorScheme(const QString &path, const QPalette &base);

// Whether this process is the AppImage: APPIMAGE is set and the bundled Qt's
// plugins sit beside the binary. The variable alone would also be true for a
// system build started from inside some other AppImage.
bool inAppImage();

// The QT_QPA_PLATFORMTHEME the desktop asked for, recorded by main() before
// it points Qt at the bundled portal theme instead. Empty when unset.
void setRequestedPlatformTheme(const QString &name);
// The tool that request names, if it has settings to read. The variable may
// list several themes; the first with settings wins. "qt5ct" means qt6ct's
// settings first: qt6ct's plugin answers to that name too, so that is what
// themes a Qt 6 program on a desktop that sets it.
std::optional<Source> requestedSource(const Environment &environment);

} // namespace hosttheme
