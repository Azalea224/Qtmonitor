// The AppImage's own reader for the settings of qt5ct, qt6ct and qtengine
// (src/hosttheme.*), which it uses because it cannot load their plugins.
//
// Every file is written into a temporary directory that stands in for $HOME,
// so nothing here depends on what the machine running the tests has set up.

#include <QDir>
#include <QFile>
#include <QFont>
#include <QPalette>
#include <QTemporaryDir>
#include <QtTest>

#include "hosttheme.h"

using hosttheme::Environment;
using hosttheme::Source;

namespace {

// A qt5ct/qt6ct colour scheme of `count` colours a group, made up for the
// test. Index 6 is Text, 10 Window and 12 Highlight in every count.
QByteArray qtctScheme(int count)
{
    const auto list = [count](const QStringList &first) {
        QStringList colors = first;
        while (colors.size() < count) {
            colors << QStringLiteral("#ff%1").arg(colors.size() * 0x010203, 6, 16, QLatin1Char('0'));
        }
        return colors.mid(0, count).join(QStringLiteral(", ")).toUtf8();
    };
    // WindowText, Button, Light, Midlight, Dark, Mid, Text, BrightText,
    // ButtonText, Base, Window, Shadow, Highlight
    const QStringList active = {"#ffeeeeee", "#ff404040", "#ff606060", "#ff505050", "#ff202020",
                                "#ff303030", "#ffdddddd", "#ffffffff", "#ffeeeeee", "#ff1a1a1a",
                                "#ff242424", "#ff000000", "#ff3584e4"};
    QStringList disabled = active;
    disabled[0] = "#ff808080";
    disabled[6] = "#ff777777";
    return "[ColorScheme]\nactive_colors=" + list(active) + "\ndisabled_colors=" + list(disabled)
        + "\ninactive_colors=" + list(active) + "\n";
}

} // namespace

class TestHostTheme : public QObject
{
    Q_OBJECT

private slots:
    void init();

    void keysRoundTrip();
    void qtctReadsPaletteFontsAndIcons();
    void qtctLeavesThePaletteAloneUnlessCustom();
    void qtctCompletesOlderSchemes_data();
    void qtctCompletesOlderSchemes();
    void qtctRejectsAShortScheme();
    void qtctFallsBackToTheSystemFile();
    void qt5ctReadsItsOwnDirectory();
    void requestedThemeIsTheFirstWithSettings();
    void qtengineReadsItsConfig();
    void qtengineFollowsItsOwnSearchOrder();
    void qtengineDefaultsItsFonts();
    void kdeSchemeMatchesKColorScheme();
    void kdeSchemeAcceptsHexColors();
    void missingSettingsAreNothing();

private:
    void write(const QString &relativePath, const QByteArray &content) const;
    QString path(const QString &relativePath) const { return m_home->filePath(relativePath); }
    Environment environment() const;

    std::unique_ptr<QTemporaryDir> m_home;
    QPalette m_base;
};

void TestHostTheme::init()
{
    m_home = std::make_unique<QTemporaryDir>();
    QVERIFY(m_home->isValid());
    // A base no scheme in these tests produces, so a role left alone shows.
    m_base = QPalette(QColor(1, 2, 3));
}

void TestHostTheme::write(const QString &relativePath, const QByteArray &content) const
{
    const QString target = path(relativePath);
    QVERIFY(QDir().mkpath(QFileInfo(target).path()));
    QFile file(target);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(content);
}

Environment TestHostTheme::environment() const
{
    Environment environment;
    environment.home = m_home->path();
    environment.configDirs = {path(QStringLiteral("etc/xdg"))};
    return environment;
}

void TestHostTheme::keysRoundTrip()
{
    for (const Source source : {Source::Qt5ct, Source::Qt6ct, Source::QtEngine}) {
        QCOMPARE(hosttheme::sourceFromKey(hosttheme::key(source)), std::optional<Source>(source));
    }
    QVERIFY(!hosttheme::sourceFromKey(QStringLiteral("kde")));
    QVERIFY(!hosttheme::sourceFromKey(QString()));
}

void TestHostTheme::qtctReadsPaletteFontsAndIcons()
{
    write(QStringLiteral("schemes/dark.conf"), qtctScheme(QPalette::NColorRoles));
    // As qt6ct writes it: "~" for home, the fonts as quoted QFont strings.
    write(QStringLiteral(".config/qt6ct/qt6ct.conf"),
          "[Appearance]\n"
          "color_scheme_path=~/schemes/dark.conf\n"
          "custom_palette=true\n"
          "icon_theme=Papirus-Dark\n"
          "standard_dialogs=default\n"
          "style=kvantum\n"
          "\n"
          "[Fonts]\n"
          "fixed=\"JetBrains Mono,11,-1,5,400,0,0,0,0,0,0,0,0,0,0,1\"\n"
          "general=\"Inter,10,-1,5,700,0,0,0,0,0,0,0,0,0,0,1\"\n");

    const std::optional<hosttheme::Theme> theme =
        hosttheme::load(Source::Qt6ct, environment(), m_base);
    QVERIFY(theme);
    QCOMPARE(theme->configFile, path(QStringLiteral(".config/qt6ct/qt6ct.conf")));
    QCOMPARE(theme->iconTheme, QStringLiteral("Papirus-Dark"));
    QCOMPARE(theme->style, QStringLiteral("kvantum"));

    QVERIFY(theme->palette);
    const QPalette &palette = *theme->palette;
    QCOMPARE(palette.color(QPalette::Active, QPalette::Window), QColor(0x24, 0x24, 0x24));
    QCOMPARE(palette.color(QPalette::Active, QPalette::WindowText), QColor(0xee, 0xee, 0xee));
    QCOMPARE(palette.color(QPalette::Active, QPalette::Highlight), QColor(0x35, 0x84, 0xe4));
    QCOMPARE(palette.color(QPalette::Inactive, QPalette::Text), QColor(0xdd, 0xdd, 0xdd));
    QCOMPARE(palette.color(QPalette::Disabled, QPalette::Text), QColor(0x77, 0x77, 0x77));
    QCOMPARE(palette.color(QPalette::Disabled, QPalette::WindowText), QColor(0x80, 0x80, 0x80));

    QVERIFY(theme->font);
    QCOMPARE(theme->font->family(), QStringLiteral("Inter"));
    QCOMPARE(theme->font->pointSize(), 10);
    QCOMPARE(theme->font->weight(), QFont::Bold);
    QVERIFY(theme->fixedFont);
    QCOMPARE(theme->fixedFont->family(), QStringLiteral("JetBrains Mono"));
    QCOMPARE(theme->fixedFont->pointSize(), 11);
}

void TestHostTheme::qtctLeavesThePaletteAloneUnlessCustom()
{
    write(QStringLiteral("schemes/dark.conf"), qtctScheme(QPalette::NColorRoles));
    // A scheme is named but not switched on: the tool would keep Qt's own
    // palette, so there is none to apply.
    write(QStringLiteral(".config/qt6ct/qt6ct.conf"),
          "[Appearance]\ncolor_scheme_path=" + path(QStringLiteral("schemes/dark.conf")).toUtf8()
              + "\ncustom_palette=false\nicon_theme=breeze\n");
    const std::optional<hosttheme::Theme> theme =
        hosttheme::load(Source::Qt6ct, environment(), m_base);
    QVERIFY(theme);
    QVERIFY(!theme->palette);
    QVERIFY(!theme->font);
    QCOMPARE(theme->iconTheme, QStringLiteral("breeze"));
}

void TestHostTheme::qtctCompletesOlderSchemes_data()
{
    QTest::addColumn<int>("count");
    // qt5ct before Qt 5.12: no PlaceholderText, no Accent.
    QTest::newRow("20 colours") << 20;
    // qt5ct since, and qt6ct's own shipped schemes: no Accent.
    QTest::newRow("21 colours") << 21;
    QTest::newRow("22 colours") << 22;
}

void TestHostTheme::qtctCompletesOlderSchemes()
{
    QFETCH(int, count);
    write(QStringLiteral("scheme.conf"), qtctScheme(count));
    const std::optional<QPalette> palette =
        hosttheme::qtctColorScheme(path(QStringLiteral("scheme.conf")), m_base);
    QVERIFY(palette);
    QCOMPARE(palette->color(QPalette::Active, QPalette::Window), QColor(0x24, 0x24, 0x24));
    if (count <= QPalette::PlaceholderText) {
        // The text colour at half strength, as qt5ct makes it up.
        QCOMPARE(palette->color(QPalette::Active, QPalette::PlaceholderText),
                 QColor(0xdd, 0xdd, 0xdd, 128));
        QCOMPARE(palette->color(QPalette::Disabled, QPalette::PlaceholderText),
                 QColor(0x77, 0x77, 0x77, 128));
    }
    if (count <= QPalette::Accent) {
        QCOMPARE(palette->color(QPalette::Active, QPalette::Accent), QColor(0x35, 0x84, 0xe4));
    }
}

void TestHostTheme::qtctRejectsAShortScheme()
{
    write(QStringLiteral("scheme.conf"), qtctScheme(12));
    QVERIFY(!hosttheme::qtctColorScheme(path(QStringLiteral("scheme.conf")), m_base));
    write(QStringLiteral("empty.conf"), "[ColorScheme]\n");
    QVERIFY(!hosttheme::qtctColorScheme(path(QStringLiteral("empty.conf")), m_base));
    QVERIFY(!hosttheme::qtctColorScheme(path(QStringLiteral("absent.conf")), m_base));
}

void TestHostTheme::qtctFallsBackToTheSystemFile()
{
    // A distribution's default, which the tool would copy into the user's
    // directory on first use.
    write(QStringLiteral("etc/xdg/qt6ct/qt6ct.conf"), "[Appearance]\nicon_theme=system-wide\n");
    std::optional<hosttheme::Theme> theme = hosttheme::load(Source::Qt6ct, environment(), m_base);
    QVERIFY(theme);
    QCOMPARE(theme->iconTheme, QStringLiteral("system-wide"));

    // The user's own file wins, and $XDG_CONFIG_HOME moves it.
    write(QStringLiteral("xdg/qt6ct/qt6ct.conf"), "[Appearance]\nicon_theme=mine\n");
    Environment moved = environment();
    moved.configHome = path(QStringLiteral("xdg"));
    theme = hosttheme::load(Source::Qt6ct, moved, m_base);
    QVERIFY(theme);
    QCOMPARE(theme->iconTheme, QStringLiteral("mine"));
}

void TestHostTheme::qt5ctReadsItsOwnDirectory()
{
    write(QStringLiteral(".config/qt6ct/qt6ct.conf"), "[Appearance]\nicon_theme=six\n");
    write(QStringLiteral(".config/qt5ct/qt5ct.conf"),
          "[Appearance]\nicon_theme=five\n\n"
          // Qt 5's ten-field font string.
          "[Fonts]\ngeneral=\"Noto Sans,9,-1,5,50,0,0,0,0,0\"\n");
    const std::optional<hosttheme::Theme> theme =
        hosttheme::load(Source::Qt5ct, environment(), m_base);
    QVERIFY(theme);
    QCOMPARE(theme->iconTheme, QStringLiteral("five"));
    QVERIFY(theme->font);
    QCOMPARE(theme->font->family(), QStringLiteral("Noto Sans"));
    QCOMPARE(theme->font->pointSize(), 9);
    QCOMPARE(theme->font->weight(), QFont::Normal);
}

void TestHostTheme::requestedThemeIsTheFirstWithSettings()
{
    // Nothing to read: nothing to start from, whatever the desktop names.
    hosttheme::setRequestedPlatformTheme(QStringLiteral("qt5ct"));
    QVERIFY(!hosttheme::requestedSource(environment()));

    // qt6ct's plugin answers to "qt5ct" as well, so on a desktop that sets
    // it a Qt 6 program is themed from qt6ct's settings when there are any.
    write(QStringLiteral(".config/qt5ct/qt5ct.conf"), "[Appearance]\nicon_theme=five\n");
    QCOMPARE(hosttheme::requestedSource(environment()), std::optional<Source>(Source::Qt5ct));
    write(QStringLiteral(".config/qt6ct/qt6ct.conf"), "[Appearance]\nicon_theme=six\n");
    QCOMPARE(hosttheme::requestedSource(environment()), std::optional<Source>(Source::Qt6ct));

    // A list is tried in its order, past names this cannot read and past
    // tools that have no settings.
    hosttheme::setRequestedPlatformTheme(QStringLiteral("gtk3:qtengine:qt6ct"));
    QCOMPARE(hosttheme::requestedSource(environment()), std::optional<Source>(Source::Qt6ct));
    write(QStringLiteral(".config/qtengine/config.json"), "{}");
    QCOMPARE(hosttheme::requestedSource(environment()), std::optional<Source>(Source::QtEngine));

    // A theme this has no reader for, and no request at all.
    hosttheme::setRequestedPlatformTheme(QStringLiteral("xdgdesktopportal"));
    QVERIFY(!hosttheme::requestedSource(environment()));
    hosttheme::setRequestedPlatformTheme(QString());
    QVERIFY(!hosttheme::requestedSource(environment()));
}

void TestHostTheme::qtengineReadsItsConfig()
{
    QVERIFY(QFile::copy(QStringLiteral(QTMONITOR_FIXTURE_DIR "/hosttheme-dark.colors"),
                        path(QStringLiteral("dark.colors"))));
    write(QStringLiteral(".config/qtengine/config.json"),
          R"({
    "theme": {
        "colorScheme": "~/dark.colors",
        "iconTheme": "Papirus-Dark",
        "style": "Darkly",
        "font": { "family": "Inter", "size": 12, "weight": -1 },
        "fontFixed": { "family": "Monospace", "size": 13, "weight": 700 }
    },
    "misc": { "menusHaveIcons": true }
})");

    const std::optional<hosttheme::Theme> theme =
        hosttheme::load(Source::QtEngine, environment(), m_base);
    QVERIFY(theme);
    QCOMPARE(theme->iconTheme, QStringLiteral("Papirus-Dark"));
    QCOMPARE(theme->style, QStringLiteral("Darkly"));
    QVERIFY(theme->font);
    QCOMPARE(theme->font->family(), QStringLiteral("Inter"));
    QCOMPARE(theme->font->pointSize(), 12);
    QVERIFY(theme->fixedFont);
    QCOMPARE(theme->fixedFont->pointSize(), 13);
    QCOMPARE(theme->fixedFont->weight(), QFont::Bold);
    QVERIFY(theme->palette);
    QCOMPARE(theme->palette->color(QPalette::Active, QPalette::Window), QColor(42, 46, 50));
}

void TestHostTheme::qtengineFollowsItsOwnSearchOrder()
{
    const auto config = [](const char *icons) {
        return QByteArray("{\"theme\": {\"iconTheme\": \"") + icons + "\"}}";
    };
    const auto icons = [this](const Environment &environment) {
        const std::optional<hosttheme::Theme> theme =
            hosttheme::load(Source::QtEngine, environment, m_base);
        return theme ? theme->iconTheme : QStringLiteral("<none>");
    };

    Environment env = environment();
    env.configHome = path(QStringLiteral("xdg"));
    env.qtengineConfig = path(QStringLiteral("elsewhere.json"));

    write(QStringLiteral("etc/xdg/qtengine/config.json"), config("system"));
    QCOMPARE(icons(env), QStringLiteral("system"));
    // ~/.config is looked in even when $XDG_CONFIG_HOME points elsewhere.
    write(QStringLiteral(".config/qtengine/config.json"), config("home"));
    QCOMPARE(icons(env), QStringLiteral("home"));
    write(QStringLiteral("xdg/qtengine/config.json"), config("xdg"));
    QCOMPARE(icons(env), QStringLiteral("xdg"));
    // $QTENGINE_CONFIG counts only once its file exists.
    write(QStringLiteral("elsewhere.json"), config("variable"));
    QCOMPARE(icons(env), QStringLiteral("variable"));
}

void TestHostTheme::qtengineDefaultsItsFonts()
{
    // No colour scheme, and a fractional size, which qtengine ignores.
    write(QStringLiteral(".config/qtengine/config.json"),
          "{\"theme\": {\"font\": {\"size\": 10.5}}}");
    const std::optional<hosttheme::Theme> theme =
        hosttheme::load(Source::QtEngine, environment(), m_base);
    QVERIFY(theme);
    QVERIFY(!theme->palette);
    QVERIFY(theme->iconTheme.isEmpty());
    QVERIFY(theme->font);
    QCOMPARE(theme->font->family(), QStringLiteral("Sans Serif"));
    QCOMPARE(theme->font->pointSize(), 11);
    QVERIFY(theme->fixedFont);
    QCOMPARE(theme->fixedFont->family(), QStringLiteral("monospace"));

    write(QStringLiteral(".config/qtengine/config.json"), "not json");
    QVERIFY(!hosttheme::load(Source::QtEngine, environment(), m_base));
}

void TestHostTheme::kdeSchemeMatchesKColorScheme()
{
    // The expected colours are KColorScheme::createApplicationPalette()'s
    // for this file, read off the real library. They cover what a straight
    // copy of the file's values would get wrong: the disabled and inactive
    // effects, the inactive selection, the "[...][Inactive]" subgroup, the
    // bevel shades and the tooltip that keeps its active colours.
    const std::optional<QPalette> read = hosttheme::kdeColorScheme(
        QStringLiteral(QTMONITOR_FIXTURE_DIR "/hosttheme-dark.colors"), m_base);
    QVERIFY(read);
    const QPalette &palette = *read;

    struct Expected {
        QPalette::ColorGroup group;
        QPalette::ColorRole role;
        QRgb color;
    };
    const Expected expected[] = {
        {QPalette::Active, QPalette::WindowText, 0xfffcfcfc},
        {QPalette::Active, QPalette::Window, 0xff2a2e32},
        {QPalette::Active, QPalette::Base, 0xff1b1e20},
        {QPalette::Active, QPalette::AlternateBase, 0xff232629},
        {QPalette::Active, QPalette::Text, 0xfffcfcfc},
        {QPalette::Active, QPalette::Button, 0xff31363b},
        {QPalette::Active, QPalette::Highlight, 0xff3daee9},
        {QPalette::Active, QPalette::HighlightedText, 0xfffcfcfc},
        {QPalette::Active, QPalette::Accent, 0xff3daee9},
        {QPalette::Active, QPalette::Link, 0xff1d99f3},
        {QPalette::Active, QPalette::PlaceholderText, 0xffa1a9b1},
        {QPalette::Active, QPalette::ToolTipBase, 0xff31363b},
        {QPalette::Active, QPalette::Light, 0xff40464c},
        {QPalette::Active, QPalette::Mid, 0xff25292c},
        {QPalette::Active, QPalette::Shadow, 0xff121415},

        {QPalette::Inactive, QPalette::WindowText, 0xffc0c0c0},
        {QPalette::Inactive, QPalette::Window, 0xff3e4042},
        {QPalette::Inactive, QPalette::Base, 0xff202021},
        {QPalette::Inactive, QPalette::Text, 0xffefefef},
        {QPalette::Inactive, QPalette::Button, 0xff343638},
        {QPalette::Inactive, QPalette::Highlight, 0xff3f545e},
        {QPalette::Inactive, QPalette::HighlightedText, 0xffb8c1c6},
        {QPalette::Inactive, QPalette::Link, 0xff5394c3},
        {QPalette::Inactive, QPalette::PlaceholderText, 0xff9da2a6},
        {QPalette::Inactive, QPalette::ToolTipBase, 0xff31363b},
        {QPalette::Inactive, QPalette::Light, 0xff535558},
        {QPalette::Inactive, QPalette::Shadow, 0xff1a1b1c},

        {QPalette::Disabled, QPalette::WindowText, 0xff5e6061},
        {QPalette::Disabled, QPalette::Window, 0xff2d2f32},
        {QPalette::Disabled, QPalette::Base, 0xff232526},
        {QPalette::Disabled, QPalette::AlternateBase, 0xff282a2c},
        {QPalette::Disabled, QPalette::Text, 0xff57595a},
        {QPalette::Disabled, QPalette::Button, 0xff313538},
        {QPalette::Disabled, QPalette::Highlight, 0xff2d2f32},
        {QPalette::Disabled, QPalette::HighlightedText, 0xff5e6061},
        {QPalette::Disabled, QPalette::Link, 0xff234257},
        {QPalette::Disabled, QPalette::PlaceholderText, 0xff424548},
        {QPalette::Disabled, QPalette::ToolTipBase, 0xff31363b},
        {QPalette::Disabled, QPalette::Mid, 0xff272a2c},
        {QPalette::Disabled, QPalette::Shadow, 0xff131415},
    };
    for (const Expected &entry : expected) {
        const QColor actual = palette.color(entry.group, entry.role);
        const QColor wanted = QColor::fromRgba(entry.color);
        // One step of slack per channel for floating-point rounding on
        // another libm; a wrong formula is off by far more.
        const int off = std::max({std::abs(actual.red() - wanted.red()),
                                  std::abs(actual.green() - wanted.green()),
                                  std::abs(actual.blue() - wanted.blue())});
        QVERIFY2(off <= 1, qPrintable(QStringLiteral("group %1 role %2: %3, expected %4")
                                          .arg(entry.group)
                                          .arg(entry.role)
                                          .arg(actual.name(), wanted.name())));
    }
    // A role the scheme has nothing for keeps the base's.
    QCOMPARE(palette.color(QPalette::Active, QPalette::BrightText),
             m_base.color(QPalette::Active, QPalette::BrightText));
}

void TestHostTheme::kdeSchemeAcceptsHexColors()
{
    // Schemes written by other tools use "#rrggbb" where KDE's own write
    // "r,g,b". Disabled effects are switched off so the values come through.
    write(QStringLiteral("hex.colors"),
          "[ColorEffects:Disabled]\nEnable=false\n"
          "[Colors:Window]\nBackgroundNormal=#141b1c\nForegroundNormal=#a3adb0\n"
          "[Colors:View]\nBackgroundNormal=10, 15, 16\nForegroundNormal=221,231,234,255\n"
          "[Colors:Button]\nBackgroundNormal=not-a-colour\n");
    const std::optional<QPalette> palette =
        hosttheme::kdeColorScheme(path(QStringLiteral("hex.colors")), m_base);
    QVERIFY(palette);
    QCOMPARE(palette->color(QPalette::Active, QPalette::Window), QColor(0x14, 0x1b, 0x1c));
    QCOMPARE(palette->color(QPalette::Active, QPalette::WindowText), QColor(0xa3, 0xad, 0xb0));
    QCOMPARE(palette->color(QPalette::Disabled, QPalette::WindowText), QColor(0xa3, 0xad, 0xb0));
    QCOMPARE(palette->color(QPalette::Active, QPalette::Base), QColor(10, 15, 16));
    QCOMPARE(palette->color(QPalette::Active, QPalette::Text), QColor(221, 231, 234));
    // Unreadable, so KColorScheme's default for a button.
    QCOMPARE(palette->color(QPalette::Active, QPalette::Button), QColor(252, 252, 252));
}

void TestHostTheme::missingSettingsAreNothing()
{
    for (const Source source : {Source::Qt5ct, Source::Qt6ct, Source::QtEngine}) {
        QVERIFY(hosttheme::configFile(source, environment()).isEmpty());
        QVERIFY(!hosttheme::load(source, environment(), m_base));
    }
    QVERIFY(!hosttheme::kdeColorScheme(path(QStringLiteral("absent.colors")), m_base));
}

QTEST_MAIN(TestHostTheme)
#include "tst_hosttheme.moc"
