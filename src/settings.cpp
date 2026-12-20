#include "settings.h"

#include <QApplication>
#include <QFontDatabase>
#include <QIcon>
#include <QPalette>
#include <QStyleHints>

#include "config.h"

#include <algorithm>

namespace {

constexpr const char *kGroup = "General";

// Below a quarter second the sampling costs more than the readings are worth;
// above ten the graphs stop being a live view of anything.
constexpr int kMinIntervalMsec = 250;
constexpr int kMaxIntervalMsec = 10000;

QString key(const char *name)
{
    return QLatin1String(kGroup) + QLatin1Char('/') + QLatin1String(name);
}

// Both overrides are spelled out rather than derived from a style, because a
// style's idea of "standard" is whatever its own theme happens to be. These
// are plain, neutral schemes that any Qt style can draw.
QPalette buildPalette(bool dark)
{
    const QColor window = dark ? QColor(0x35, 0x35, 0x35) : QColor(0xef, 0xef, 0xef);
    const QColor text = dark ? QColor(0xff, 0xff, 0xff) : QColor(0x00, 0x00, 0x00);
    const QColor base = dark ? QColor(0x2a, 0x2a, 0x2a) : QColor(0xff, 0xff, 0xff);
    const QColor alternate = dark ? QColor(0x3a, 0x3a, 0x3a) : QColor(0xf7, 0xf7, 0xf7);
    const QColor highlight = dark ? QColor(0x2a, 0x82, 0xda) : QColor(0x30, 0x8c, 0xc6);
    const QColor disabled = dark ? QColor(0x7f, 0x7f, 0x7f) : QColor(0xa0, 0xa0, 0xa0);

    QPalette palette;
    palette.setColor(QPalette::Window, window);
    palette.setColor(QPalette::WindowText, text);
    palette.setColor(QPalette::Base, base);
    palette.setColor(QPalette::AlternateBase, alternate);
    palette.setColor(QPalette::Text, text);
    palette.setColor(QPalette::ToolTipBase, window);
    palette.setColor(QPalette::ToolTipText, text);
    palette.setColor(QPalette::Button, window);
    palette.setColor(QPalette::ButtonText, text);
    palette.setColor(QPalette::BrightText, QColor(0xff, 0x40, 0x40));
    palette.setColor(QPalette::Highlight, highlight);
    palette.setColor(QPalette::HighlightedText,
                     dark ? QColor(0x00, 0x00, 0x00) : QColor(0xff, 0xff, 0xff));
    palette.setColor(QPalette::Link, highlight);
    palette.setColor(QPalette::LinkVisited, highlight.darker(120));

    QColor placeholder = text;
    placeholder.setAlpha(128);
    palette.setColor(QPalette::PlaceholderText, placeholder);

    for (const QPalette::ColorRole role :
         {QPalette::WindowText, QPalette::Text, QPalette::ButtonText,
          QPalette::HighlightedText}) {
        palette.setColor(QPalette::Disabled, role, disabled);
    }
    palette.setColor(QPalette::Disabled, QPalette::Highlight,
                     dark ? QColor(0x50, 0x50, 0x50) : QColor(0xd0, 0xd0, 0xd0));
    return palette;
}

} // namespace

Settings::Settings()
    : m_systemPalette(QApplication::palette())
    , m_systemFont(QApplication::font())
    , m_systemIconTheme(QIcon::themeName())
{
    const QSettings &group = config::store();
    m_pollIntervalMsec = std::clamp(group.value(key("pollIntervalMsec"), 1000).toInt(),
                                    kMinIntervalMsec, kMaxIntervalMsec);
    m_temperatureUnit = group.value(key("temperatureUnit")).toString() == QLatin1String("F")
        ? TemperatureUnit::Fahrenheit
        : TemperatureUnit::Celsius;

    const QVariant storedTheme = group.value(key("theme"));
    const QString theme = storedTheme.toString();
    if (theme == QLatin1String("light")) {
        m_theme = Theme::Light;
    } else if (theme == QLatin1String("dark")) {
        m_theme = Theme::Dark;
    } else if (const std::optional<hosttheme::Source> source = hosttheme::sourceFromKey(theme)) {
        m_theme = themeOf(*source);
    } else {
        m_theme = Theme::System;
    }
    // Never chosen, inside the AppImage: start from the tool the desktop
    // names in QT_QPA_PLATFORMTHEME, if its settings are there to read. That
    // is the theme the desktop asked for, which the AppImage cannot load as
    // a plugin. Not stored: it follows the variable until the user chooses.
    if (!storedTheme.isValid() && hosttheme::inAppImage()) {
        if (const std::optional<hosttheme::Source> requested =
                hosttheme::requestedSource(hosttheme::Environment::current())) {
            m_theme = themeOf(*requested);
        }
    }

    m_showKernelThreads = group.value(key("showKernelThreads"), false).toBool();
}

Settings &Settings::instance()
{
    static Settings settings;
    return settings;
}

void Settings::setPollIntervalMsec(int msec)
{
    const int clamped = std::clamp(msec, kMinIntervalMsec, kMaxIntervalMsec);
    if (clamped == m_pollIntervalMsec) {
        return;
    }
    m_pollIntervalMsec = clamped;

    QSettings &group = config::store();
    group.setValue(key("pollIntervalMsec"), clamped);
    group.sync();

    emit pollIntervalChanged(clamped);
}

void Settings::setTemperatureUnit(TemperatureUnit unit)
{
    if (unit == m_temperatureUnit) {
        return;
    }
    m_temperatureUnit = unit;

    QSettings &group = config::store();
    group.setValue(key("temperatureUnit"),
                   unit == TemperatureUnit::Fahrenheit ? QStringLiteral("F")
                                                       : QStringLiteral("C"));
    group.sync();

    emit temperatureUnitChanged();
}

void Settings::setTheme(Theme theme)
{
    if (theme == m_theme) {
        return;
    }
    m_theme = theme;

    QSettings &group = config::store();
    switch (theme) {
    case Theme::Light:
        group.setValue(key("theme"), QStringLiteral("light"));
        break;
    case Theme::Dark:
        group.setValue(key("theme"), QStringLiteral("dark"));
        break;
    case Theme::System:
        group.setValue(key("theme"), QStringLiteral("system"));
        break;
    case Theme::Qt5ct:
    case Theme::Qt6ct:
    case Theme::QtEngine:
        group.setValue(key("theme"), hosttheme::key(*hostSource(theme)));
        break;
    }
    group.sync();

    applyTheme();
    emit themeChanged();
}

Settings::Theme Settings::effectiveTheme() const
{
    return hostSource(m_theme) && !hosttheme::inAppImage() ? Theme::System : m_theme;
}

std::optional<hosttheme::Source> Settings::hostSource(Theme theme)
{
    switch (theme) {
    case Theme::Qt5ct:
        return hosttheme::Source::Qt5ct;
    case Theme::Qt6ct:
        return hosttheme::Source::Qt6ct;
    case Theme::QtEngine:
        return hosttheme::Source::QtEngine;
    default:
        return std::nullopt;
    }
}

Settings::Theme Settings::themeOf(hosttheme::Source source)
{
    switch (source) {
    case hosttheme::Source::Qt5ct:
        return Theme::Qt5ct;
    case hosttheme::Source::Qt6ct:
        return Theme::Qt6ct;
    case hosttheme::Source::QtEngine:
        break;
    }
    return Theme::QtEngine;
}

QFont Settings::fixedFont() const
{
    return m_hostTheme && m_hostTheme->fixedFont
        ? *m_hostTheme->fixedFont
        : QFontDatabase::systemFont(QFontDatabase::FixedFont);
}

void Settings::setShowKernelThreads(bool show)
{
    if (show == m_showKernelThreads) {
        return;
    }
    m_showKernelThreads = show;

    QSettings &group = config::store();
    group.setValue(key("showKernelThreads"), show);
    group.sync();

    emit showKernelThreadsChanged(show);
}

void Settings::applyTheme()
{
    QStyleHints *hints = QApplication::styleHints();
    if (!hints) {
        return;
    }

    const Theme theme = effectiveTheme();
    m_hostTheme.reset();
    if (const std::optional<hosttheme::Source> source = hostSource(theme)) {
        m_hostTheme =
            hosttheme::load(*source, hosttheme::Environment::current(), m_systemPalette);
    }

    // Font and icon theme: the host theme's while one is in effect, the
    // desktop's again afterwards.
    if (m_hostTheme && m_hostTheme->font) {
        QApplication::setFont(*m_hostTheme->font);
        m_fontReplaced = true;
    } else if (m_fontReplaced) {
        QApplication::setFont(m_systemFont);
        m_fontReplaced = false;
    }
    if (m_hostTheme && !m_hostTheme->iconTheme.isEmpty()) {
        QIcon::setThemeName(m_hostTheme->iconTheme);
        m_iconThemeReplaced = true;
    } else if (m_iconThemeReplaced) {
        QIcon::setThemeName(m_systemIconTheme);
        m_iconThemeReplaced = false;
    }

    switch (theme) {
    case Theme::Light:
        hints->setColorScheme(Qt::ColorScheme::Light);
        QApplication::setPalette(buildPalette(false));
        break;
    case Theme::Dark:
        hints->setColorScheme(Qt::ColorScheme::Dark);
        QApplication::setPalette(buildPalette(true));
        break;
    case Theme::Qt5ct:
    case Theme::Qt6ct:
    case Theme::QtEngine:
        if (m_hostTheme && m_hostTheme->palette) {
            const QPalette &palette = *m_hostTheme->palette;
            // The scheme is told to Qt as well, as the tools' own plugins
            // tell it: dark below a light-grey window.
            const bool dark = qGray(palette.color(QPalette::Window).rgb()) < 192;
            hints->setColorScheme(dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
            QApplication::setPalette(palette);
            break;
        }
        // No settings to read, or none for the colours: the desktop's.
        Q_FALLTHROUGH();
    case Theme::System:
        // Hands the choice back to the platform theme, which is the default
        // and the only mode that follows a desktop-wide light/dark switch.
        hints->unsetColorScheme();
        QApplication::setPalette(m_systemPalette);
        break;
    }
}

double Settings::toDisplayTemperature(double celsius) const
{
    return m_temperatureUnit == TemperatureUnit::Fahrenheit
        ? celsius * 9.0 / 5.0 + 32.0
        : celsius;
}

QString Settings::formatTemperature(double celsius) const
{
    if (m_temperatureUnit == TemperatureUnit::Fahrenheit) {
        return tr("%1 °F").arg(toDisplayTemperature(celsius), 0, 'f', 0);
    }
    return tr("%1 °C").arg(celsius, 0, 'f', 0);
}

int Settings::sampleCount(int seconds) const
{
    // Two points are the fewest that can draw a line.
    return std::max(2, seconds * 1000 / m_pollIntervalMsec);
}

QVector<int> Settings::pollIntervalChoices()
{
    return {500, 1000, 2000, 5000};
}

QString Settings::describePollInterval(int msec)
{
    if (msec % 1000 == 0) {
        // %n rather than a hand-rolled 1-vs-many branch: languages with more
        // than two plural forms cannot be expressed by that branch, and Qt
        // picks the right form from the translation's own plural rule.
        return tr("%n second(s)", "poll interval", msec / 1000);
    }
    return tr("%1 seconds", "fractional poll interval")
        .arg(msec / 1000.0, 0, 'f', 1);
}
