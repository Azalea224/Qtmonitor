#include "hosttheme.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QVariant>

#include <algorithm>
#include <cmath>

namespace hosttheme {

namespace {

// ------------------------------------------------------------- colour maths
//
// KColorScheme derives the disabled and inactive colours, and the bevel
// shades, in a hue/chroma/luma space (Rec. 709 luma over gamma-2.2 linear
// light). What follows is that arithmetic as KColorUtils and KColorScheme
// (KDE Frameworks 6) perform it, written out again here: a palette that is
// only roughly right would show as disabled text of the wrong weight on
// every theme.

double normalize(double value)
{
    return value < 1.0 ? (value > 0.0 ? value : 0.0) : 1.0;
}

double toLinear(double channel)
{
    return std::pow(normalize(channel), 2.2);
}

double fromLinear(double channel)
{
    return std::pow(normalize(channel), 1.0 / 2.2);
}

double wrapUnit(double value)
{
    const double remainder = std::fmod(value, 1.0);
    return remainder < 0.0 ? 1.0 + remainder : (remainder > 0.0 ? remainder : 0.0);
}

constexpr double kLumaRed = 0.2126;
constexpr double kLumaGreen = 0.7152;
constexpr double kLumaBlue = 0.0722;

double lumaOfLinear(double r, double g, double b)
{
    return r * kLumaRed + g * kLumaGreen + b * kLumaBlue;
}

double luma(const QColor &color)
{
    return lumaOfLinear(toLinear(color.redF()), toLinear(color.greenF()),
                        toLinear(color.blueF()));
}

struct Hcy {
    double h = 0.0;
    double c = 0.0;
    double y = 0.0;
    double a = 1.0;

    explicit Hcy(const QColor &color)
    {
        const double r = toLinear(color.redF());
        const double g = toLinear(color.greenF());
        const double b = toLinear(color.blueF());
        a = color.alphaF();
        y = lumaOfLinear(r, g, b);

        const double high = std::max({r, g, b});
        const double low = std::min({r, g, b});
        const double span = 6.0 * (high - low);
        if (low == high) {
            h = 0.0;
        } else if (r == high) {
            h = (g - b) / span;
        } else if (g == high) {
            h = (b - r) / span + 1.0 / 3.0;
        } else {
            h = (r - g) / span + 2.0 / 3.0;
        }

        if (r == g && g == b) {
            c = 0.0;
        } else {
            c = std::max((y - low) / y, (high - y) / (1.0 - y));
        }
    }

    QColor toColor() const
    {
        const double hue = wrapUnit(h);
        const double chroma = normalize(c);
        const double light = normalize(y);

        // The hue's sextant decides which channel is the top one, which the
        // bottom, and how far along the middle one is (`th`); `tm` is the
        // luma of the fully saturated colour of that hue.
        const double sextant = hue * 6.0;
        double th = 0.0;
        double tm = 0.0;
        if (sextant < 1.0) {
            th = sextant;
            tm = kLumaRed + kLumaGreen * th;
        } else if (sextant < 2.0) {
            th = 2.0 - sextant;
            tm = kLumaGreen + kLumaRed * th;
        } else if (sextant < 3.0) {
            th = sextant - 2.0;
            tm = kLumaGreen + kLumaBlue * th;
        } else if (sextant < 4.0) {
            th = 4.0 - sextant;
            tm = kLumaBlue + kLumaGreen * th;
        } else if (sextant < 5.0) {
            th = sextant - 4.0;
            tm = kLumaBlue + kLumaRed * th;
        } else {
            th = 6.0 - sextant;
            tm = kLumaRed + kLumaBlue * th;
        }

        double top = 0.0;
        double middle = 0.0;
        double bottom = 0.0;
        if (tm >= light) {
            top = light + light * chroma * (1.0 - tm) / tm;
            middle = light + light * chroma * (th - tm) / tm;
            bottom = light - light * chroma;
        } else {
            top = light + (1.0 - light) * chroma;
            middle = light + (1.0 - light) * chroma * (th - tm) / (1.0 - tm);
            bottom = light - (1.0 - light) * chroma * tm / (1.0 - tm);
        }

        double r = 0.0;
        double g = 0.0;
        double b = 0.0;
        if (sextant < 1.0) {
            r = top, g = middle, b = bottom;
        } else if (sextant < 2.0) {
            r = middle, g = top, b = bottom;
        } else if (sextant < 3.0) {
            r = bottom, g = top, b = middle;
        } else if (sextant < 4.0) {
            r = bottom, g = middle, b = top;
        } else if (sextant < 5.0) {
            r = middle, g = bottom, b = top;
        } else {
            r = top, g = bottom, b = middle;
        }
        return QColor::fromRgbF(float(fromLinear(r)), float(fromLinear(g)),
                                float(fromLinear(b)), float(a));
    }
};

QColor lighten(const QColor &color, double amount, double chromaInverseGain)
{
    Hcy hcy(color);
    hcy.y = 1.0 - normalize((1.0 - hcy.y) * (1.0 - amount));
    hcy.c = 1.0 - normalize((1.0 - hcy.c) * chromaInverseGain);
    return hcy.toColor();
}

QColor darken(const QColor &color, double amount, double chromaGain)
{
    Hcy hcy(color);
    hcy.y = normalize(hcy.y * (1.0 - amount));
    hcy.c = normalize(hcy.c * chromaGain);
    return hcy.toColor();
}

QColor shade(const QColor &color, double lumaAmount, double chromaAmount)
{
    Hcy hcy(color);
    hcy.y = normalize(hcy.y + lumaAmount);
    hcy.c = normalize(hcy.c + chromaAmount);
    return hcy.toColor();
}

// Linear blend over premultiplied channels.
QColor mix(const QColor &first, const QColor &second, double bias)
{
    if (!(bias > 0.0)) { // also a NaN
        return first;
    }
    if (bias >= 1.0) {
        return second;
    }
    const auto blend = [bias](double a, double b) { return a + (b - a) * bias; };
    const double alpha = blend(first.alphaF(), second.alphaF());
    if (alpha <= 0.0) {
        return Qt::transparent;
    }
    const auto channel = [&](double a, double b) {
        return float(normalize(blend(a * first.alphaF(), b * second.alphaF())) / alpha);
    };
    return QColor::fromRgbF(channel(first.redF(), second.redF()),
                            channel(first.greenF(), second.greenF()),
                            channel(first.blueF(), second.blueF()), float(alpha));
}

double contrastRatio(double firstLuma, double secondLuma)
{
    return firstLuma > secondLuma ? (firstLuma + 0.05) / (secondLuma + 0.05)
                                  : (secondLuma + 0.05) / (firstLuma + 0.05);
}

// Moves `base` towards `color` by `amount`, but by contrast rather than by a
// straight blend: the mix is searched for the strength that gives the
// contrast against `base` that the amount stands for.
QColor tint(const QColor &base, const QColor &color, double amount)
{
    if (!(amount > 0.0)) {
        return base;
    }
    if (amount >= 1.0) {
        return color;
    }
    const double baseLuma = luma(base);
    const auto tinted = [&](double strength) {
        Hcy result(mix(base, color, std::pow(strength, 0.3)));
        result.y = baseLuma + (result.y - baseLuma) * strength;
        return result;
    };
    const auto tintedLuma = [&](double strength) {
        const double mixed = luma(mix(base, color, std::pow(strength, 0.3)));
        return baseLuma + (mixed - baseLuma) * strength;
    };

    const double target =
        1.0 + (contrastRatio(baseLuma, luma(color)) + 1.0) * amount * amount * amount;
    double upper = 1.0;
    double lower = 0.0;
    double strength = 0.5;
    for (int i = 12; i > 0; --i) {
        strength = 0.5 * (lower + upper);
        if (contrastRatio(baseLuma, tintedLuma(strength)) > target) {
            upper = strength;
        } else {
            lower = strength;
        }
    }
    return tinted(strength).toColor();
}

// --------------------------------------------------------- KDE colour scheme

// A KConfig file, as much of it as a colour scheme uses: groups of
// key=value lines. A nested group "[Colors:Window][Inactive]" is kept under
// the name "Colors:Window][Inactive".
class KdeFile
{
public:
    explicit KdeFile(const QString &path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            return;
        }
        m_readable = true;
        QString group;
        const QList<QByteArray> lines = file.readAll().split('\n');
        for (const QByteArray &raw : lines) {
            const QString line = QString::fromUtf8(raw).trimmed();
            if (line.isEmpty() || line.startsWith(QLatin1Char('#'))
                || line.startsWith(QLatin1Char(';'))) {
                continue;
            }
            if (line.startsWith(QLatin1Char('[')) && line.endsWith(QLatin1Char(']'))) {
                group = line.mid(1, line.size() - 2);
                m_groups[group]; // a group with no keys still exists
                continue;
            }
            const int equals = line.indexOf(QLatin1Char('='));
            if (equals <= 0) {
                continue;
            }
            QString entry = line.left(equals).trimmed();
            // "Key[$i]", KConfig's immutable marker, is still that key.
            const int marker = entry.indexOf(QLatin1String("[$"));
            if (marker > 0) {
                entry.truncate(marker);
            }
            m_groups[group].insert(entry, line.mid(equals + 1).trimmed());
        }
    }

    bool isReadable() const { return m_readable; }
    bool hasGroup(const QString &group) const { return m_groups.contains(group); }

    QString text(const QString &group, const QString &entry) const
    {
        return m_groups.value(group).value(entry);
    }

    // "r,g,b", "r,g,b,a" or "#rrggbb", the forms KConfig writes and reads.
    QColor color(const QString &group, const QString &entry, const QColor &fallback) const
    {
        const QString value = text(group, entry);
        if (value.isEmpty()) {
            return fallback;
        }
        if (value.startsWith(QLatin1Char('#'))) {
            const QColor named = QColor::fromString(value);
            return named.isValid() ? named : fallback;
        }
        const QStringList parts = value.split(QLatin1Char(','));
        if (parts.size() != 3 && parts.size() != 4) {
            return fallback;
        }
        int channels[4] = {0, 0, 0, 255};
        for (int i = 0; i < parts.size(); ++i) {
            bool ok = false;
            channels[i] = parts.at(i).trimmed().toInt(&ok);
            if (!ok || channels[i] < 0 || channels[i] > 255) {
                return fallback;
            }
        }
        return QColor(channels[0], channels[1], channels[2], channels[3]);
    }

    bool boolean(const QString &group, const QString &entry, bool fallback) const
    {
        const QString value = text(group, entry).toLower();
        if (value.isEmpty()) {
            return fallback;
        }
        return value == QLatin1String("true") || value == QLatin1String("on")
            || value == QLatin1String("yes") || value == QLatin1String("1");
    }

    int integer(const QString &group, const QString &entry, int fallback) const
    {
        bool ok = false;
        const int value = text(group, entry).toInt(&ok);
        return ok ? value : fallback;
    }

    double real(const QString &group, const QString &entry, double fallback) const
    {
        bool ok = false;
        const double value = text(group, entry).toDouble(&ok);
        return ok ? value : fallback;
    }

private:
    QHash<QString, QHash<QString, QString>> m_groups;
    bool m_readable = false;
};

// The few colours of a set that a QPalette has a role for.
struct ColorSet {
    QColor background;
    QColor alternate;
    QColor text;
    QColor inactiveText;
    QColor link;
    QColor visited;
};

enum class Set { View, Window, Button, Selection, Tooltip };

QString groupOf(Set set)
{
    switch (set) {
    case Set::View:
        return QStringLiteral("Colors:View");
    case Set::Window:
        return QStringLiteral("Colors:Window");
    case Set::Button:
        return QStringLiteral("Colors:Button");
    case Set::Selection:
        return QStringLiteral("Colors:Selection");
    case Set::Tooltip:
        break;
    }
    return QStringLiteral("Colors:Tooltip");
}

// What KColorScheme assumes for a key the scheme does not have: Breeze.
ColorSet defaultsOf(Set set)
{
    ColorSet colors{QColor(255, 255, 255), QColor(247, 247, 247), QColor(35, 38, 41),
                    QColor(112, 125, 138),  QColor(41, 128, 185),  QColor(155, 89, 182)};
    switch (set) {
    case Set::View:
        break;
    case Set::Window:
        colors.background = QColor(239, 240, 241);
        colors.alternate = QColor(227, 229, 231);
        break;
    case Set::Button:
        colors.background = QColor(252, 252, 252);
        colors.alternate = QColor(163, 212, 250);
        break;
    case Set::Selection:
        colors.background = QColor(61, 174, 233);
        colors.alternate = QColor(163, 212, 250);
        colors.text = QColor(255, 255, 255);
        colors.link = QColor(253, 188, 75);
        break;
    case Set::Tooltip:
        colors.background = QColor(247, 247, 247);
        colors.alternate = QColor(239, 240, 241);
        break;
    }
    return colors;
}

// How a scheme turns its colours into those of a disabled widget or an
// inactive window: an intensity step, a colour step and, for text, a
// contrast step against its background first.
struct StateEffects {
    int intensity = 0; // 1 shade, 2 darken, 3 lighten
    int color = 0;     // 1 desaturate, 2 fade, 3 tint
    int contrast = 0;  // 1 fade, 2 tint
    double intensityAmount = 0.0;
    double colorAmount = 0.0;
    double contrastAmount = 0.0;
    QColor target = QColor(0, 0, 0, 0);

    StateEffects(const KdeFile &file, QPalette::ColorGroup state)
    {
        const bool disabled = state == QPalette::Disabled;
        const QString group = disabled ? QStringLiteral("ColorEffects:Disabled")
                                       : QStringLiteral("ColorEffects:Inactive");
        // Disabled widgets are dimmed unless the scheme says otherwise;
        // inactive windows are left alone unless it asks.
        if (!file.boolean(group, QStringLiteral("Enable"), disabled)) {
            return;
        }
        intensity = file.integer(group, QStringLiteral("IntensityEffect"), disabled ? 2 : 0);
        color = file.integer(group, QStringLiteral("ColorEffect"), disabled ? 0 : 1);
        contrast = file.integer(group, QStringLiteral("ContrastEffect"), disabled ? 1 : 2);
        intensityAmount =
            file.real(group, QStringLiteral("IntensityAmount"), disabled ? 0.10 : 0.0);
        colorAmount = file.real(group, QStringLiteral("ColorAmount"), disabled ? 0.0 : -0.9);
        contrastAmount =
            file.real(group, QStringLiteral("ContrastAmount"), disabled ? 0.65 : 0.25);
        if (color > 0) {
            target = file.color(group, QStringLiteral("Color"),
                                disabled ? QColor(56, 56, 56) : QColor(112, 111, 110));
        }
    }

    QColor background(QColor value) const
    {
        switch (intensity) {
        case 1:
            value = shade(value, intensityAmount, 0.0);
            break;
        case 2:
            value = darken(value, intensityAmount, 1.0);
            break;
        case 3:
            value = lighten(value, intensityAmount, 1.0);
            break;
        default:
            break;
        }
        switch (color) {
        case 1:
            value = darken(value, 0.0, 1.0 - colorAmount);
            break;
        case 2:
            value = mix(value, target, colorAmount);
            break;
        case 3:
            value = tint(value, target, colorAmount);
            break;
        default:
            break;
        }
        return value;
    }

    QColor foreground(QColor value, const QColor &behind) const
    {
        switch (contrast) {
        case 1:
            value = mix(value, behind, contrastAmount);
            break;
        case 2:
            value = tint(value, behind, contrastAmount);
            break;
        default:
            break;
        }
        return background(value);
    }
};

ColorSet readSet(const KdeFile &file, QPalette::ColorGroup state, Set set)
{
    QString group = groupOf(set);
    ColorSet defaults = defaultsOf(set);
    QColor selectionTint;

    if (set == Set::Selection && state != QPalette::Active) {
        // A selection in a window without focus is drawn in the window's own
        // colours, tinted with the selection colour, unless the scheme
        // turns that off; a disabled one in the window's colours as they are.
        const QString inactive = QStringLiteral("ColorEffects:Inactive");
        const bool change =
            file.boolean(inactive, QStringLiteral("ChangeSelectionColor"),
                         file.boolean(inactive, QStringLiteral("Enable"), true));
        if (state == QPalette::Disabled || change) {
            if (state == QPalette::Inactive) {
                selectionTint = file.color(group, QStringLiteral("BackgroundNormal"),
                                           defaults.background);
            }
            group = groupOf(Set::Window);
            defaults = defaultsOf(Set::Window);
        }
    }

    // A scheme may spell out its inactive colours in a subgroup.
    if (state == QPalette::Inactive) {
        const QString inactiveGroup = group + QStringLiteral("][Inactive");
        if (file.hasGroup(inactiveGroup)) {
            group = inactiveGroup;
        }
    }

    ColorSet colors;
    colors.background = file.color(group, QStringLiteral("BackgroundNormal"), defaults.background);
    colors.alternate = file.color(group, QStringLiteral("BackgroundAlternate"), defaults.alternate);
    colors.text = file.color(group, QStringLiteral("ForegroundNormal"), defaults.text);
    colors.inactiveText =
        file.color(group, QStringLiteral("ForegroundInactive"), defaults.inactiveText);
    colors.link = file.color(group, QStringLiteral("ForegroundLink"), defaults.link);
    colors.visited = file.color(group, QStringLiteral("ForegroundVisited"), defaults.visited);

    if (selectionTint.isValid()) {
        colors.background = tint(colors.background, selectionTint, 0.4);
        colors.alternate = tint(colors.alternate, selectionTint, 0.4);
    }

    if (state != QPalette::Active) {
        // Text first, against the background as it still is.
        const StateEffects effects(file, state);
        for (QColor *text : {&colors.text, &colors.inactiveText, &colors.link, &colors.visited}) {
            *text = effects.foreground(*text, colors.background);
        }
        colors.background = effects.background(colors.background);
        colors.alternate = effects.background(colors.alternate);
    }
    return colors;
}

enum class Shade { Light, Midlight, Mid, Dark, Shadow };

// The bevel colours Qt styles draw frames with, derived from the window
// background. `contrast` is the scheme's "[KDE] contrast", 0 to 1.
QColor bevel(const QColor &color, Shade role, double contrast)
{
    contrast = 1.0 > contrast ? (-1.0 < contrast ? contrast : -1.0) : 1.0;
    const double y = luma(color);
    const double yi = 1.0 - y;

    if (y < 0.006) { // black, near enough: everything is lighter
        switch (role) {
        case Shade::Light:
            return shade(color, 0.05 + 0.95 * contrast, 0.0);
        case Shade::Mid:
            return shade(color, 0.01 + 0.20 * contrast, 0.0);
        case Shade::Dark:
            return shade(color, 0.02 + 0.40 * contrast, 0.0);
        default:
            return shade(color, 0.03 + 0.60 * contrast, 0.0);
        }
    }
    if (y > 0.93) { // white, near enough: everything is darker
        switch (role) {
        case Shade::Midlight:
            return shade(color, -0.02 - 0.20 * contrast, 0.0);
        case Shade::Dark:
            return shade(color, -0.06 - 0.60 * contrast, 0.0);
        case Shade::Shadow:
            return shade(color, -0.10 - 0.90 * contrast, 0.0);
        default:
            return shade(color, -0.04 - 0.40 * contrast, 0.0);
        }
    }

    const double lightAmount = (0.05 + y * 0.55) * (0.25 + contrast * 0.75);
    const double darkAmount = (-y) * (0.55 + contrast * 0.35);
    switch (role) {
    case Shade::Light:
        return shade(color, lightAmount, 0.0);
    case Shade::Midlight:
        return shade(color, (0.15 + 0.35 * yi) * lightAmount, 0.0);
    case Shade::Mid:
        return shade(color, (0.35 + 0.15 * y) * darkAmount, 0.0);
    case Shade::Dark:
        return shade(color, darkAmount, 0.0);
    case Shade::Shadow:
        break;
    }
    return darken(shade(color, darkAmount, 0.0), 0.5 + 0.3 * y, 1.0);
}

// ----------------------------------------------------------- qt5ct / qt6ct

QString expandHome(const QString &path, const QString &home)
{
    if (path == QLatin1String("~")) {
        return home;
    }
    if (path.startsWith(QLatin1String("~/"))) {
        return home + path.mid(1);
    }
    return path;
}

// qt5ct and qt6ct allow "~" and "$NAME/" in color_scheme_path.
QString resolveQtctPath(const QString &path, const QString &home)
{
    QString resolved = expandHome(path, home);
    if (!resolved.contains(QLatin1Char('$'))) {
        return resolved;
    }
    static const QRegularExpression variable(QStringLiteral("\\$([A-Z_]+)/"));
    QRegularExpressionMatchIterator it = variable.globalMatch(resolved);
    while (it.hasNext()) {
        const QString name = it.next().captured(1);
        resolved.replace(QLatin1Char('$') + name, qEnvironmentVariable(name.toLatin1().constData()));
    }
    return resolved;
}

// A font as the tools store it: QFont::toString() text. Old qt5ct wrote the
// QFont itself, which QSettings hands back as one; and a value somebody left
// unquoted comes back split at its commas.
std::optional<QFont> fontOf(const QVariant &value)
{
    if (value.metaType().id() == QMetaType::QFont) {
        return value.value<QFont>();
    }
    const QString text = value.metaType().id() == QMetaType::QStringList
        ? value.toStringList().join(QLatin1Char(','))
        : value.toString();
    QFont font;
    if (text.isEmpty() || !font.fromString(text)) {
        return std::nullopt;
    }
    return font;
}

QString userConfigDir(const Environment &environment)
{
    return environment.configHome.isEmpty() ? environment.home + QStringLiteral("/.config")
                                            : environment.configHome;
}

QString firstExisting(const QStringList &paths)
{
    for (const QString &path : paths) {
        if (!path.isEmpty() && QFileInfo(path).isFile()) {
            return path;
        }
    }
    return {};
}

std::optional<Theme> loadQtct(Source source, const Environment &environment,
                              const QPalette &base)
{
    Theme theme;
    theme.configFile = configFile(source, environment);
    if (theme.configFile.isEmpty()) {
        return std::nullopt;
    }
    const QSettings settings(theme.configFile, QSettings::IniFormat);
    theme.style = settings.value(QStringLiteral("Appearance/style")).toString();
    theme.iconTheme = settings.value(QStringLiteral("Appearance/icon_theme")).toString();

    // The scheme counts only with "custom_palette" on; off, the tools keep
    // the palette Qt would have had without them.
    const QString scheme =
        resolveQtctPath(settings.value(QStringLiteral("Appearance/color_scheme_path")).toString(),
                        environment.home);
    if (!scheme.isEmpty()
        && settings.value(QStringLiteral("Appearance/custom_palette"), false).toBool()) {
        theme.palette = qtctColorScheme(scheme, base);
    }
    theme.font = fontOf(settings.value(QStringLiteral("Fonts/general")));
    theme.fixedFont = fontOf(settings.value(QStringLiteral("Fonts/fixed")));
    return theme;
}

// ---------------------------------------------------------------- qtengine

// A whole number at `key`, as qtengine reads its sizes and weights: anything
// else, a fraction included, is the default.
int wholeNumber(const QJsonObject &object, const QString &key, int fallback)
{
    const QJsonValue value = object.value(key);
    if (!value.isDouble() || value.toDouble() != std::floor(value.toDouble())) {
        return fallback;
    }
    return int(value.toDouble());
}

QFont engineFont(const QJsonValue &value, const QString &defaultFamily)
{
    const QJsonObject object = value.toObject();
    const QJsonValue family = object.value(QLatin1String("family"));
    return QFont(family.isString() ? family.toString() : defaultFamily,
                 wholeNumber(object, QStringLiteral("size"), 11),
                 wholeNumber(object, QStringLiteral("weight"), -1));
}

std::optional<Theme> loadQtEngine(const Environment &environment, const QPalette &base)
{
    Theme theme;
    theme.configFile = configFile(Source::QtEngine, environment);
    QFile file(theme.configFile);
    if (theme.configFile.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject()) {
        return std::nullopt;
    }
    const QJsonObject settings = document.object().value(QLatin1String("theme")).toObject();

    const QString scheme =
        expandHome(settings.value(QLatin1String("colorScheme")).toString(), environment.home);
    if (!scheme.isEmpty()) {
        theme.palette = kdeColorScheme(scheme, base);
    }
    theme.iconTheme = settings.value(QLatin1String("iconTheme")).toString();
    theme.style = settings.value(QLatin1String("style")).toString();
    // qtengine always sets both fonts, from these defaults when the file
    // names none.
    theme.font = engineFont(settings.value(QLatin1String("font")), QStringLiteral("Sans Serif"));
    theme.fixedFont =
        engineFont(settings.value(QLatin1String("fontFixed")), QStringLiteral("monospace"));
    return theme;
}

QString &requestedPlatformTheme()
{
    static QString name;
    return name;
}

} // namespace

QString key(Source source)
{
    switch (source) {
    case Source::Qt5ct:
        return QStringLiteral("qt5ct");
    case Source::Qt6ct:
        return QStringLiteral("qt6ct");
    case Source::QtEngine:
        break;
    }
    return QStringLiteral("qtengine");
}

std::optional<Source> sourceFromKey(const QString &name)
{
    for (const Source source : {Source::Qt5ct, Source::Qt6ct, Source::QtEngine}) {
        if (name.compare(key(source), Qt::CaseInsensitive) == 0) {
            return source;
        }
    }
    return std::nullopt;
}

Environment Environment::current()
{
    Environment environment;
    environment.home = qEnvironmentVariable("HOME", QDir::homePath());
    environment.configHome = qEnvironmentVariable("XDG_CONFIG_HOME");
    environment.configDirs = qEnvironmentVariable("XDG_CONFIG_DIRS", QStringLiteral("/etc/xdg"))
                                 .split(QLatin1Char(':'), Qt::SkipEmptyParts);
    environment.qtengineConfig = qEnvironmentVariable("QTENGINE_CONFIG");
    return environment;
}

QString configFile(Source source, const Environment &environment)
{
    // Relative to a configuration directory.
    const QString relative = source == Source::QtEngine
        ? QStringLiteral("qtengine/config.json")
        : QStringLiteral("%1/%1.conf").arg(key(source));

    QStringList paths;
    if (source == Source::QtEngine) {
        // qtengine's own order: its variable, $XDG_CONFIG_HOME, ~/.config,
        // then the system directories.
        paths << environment.qtengineConfig;
        if (!environment.configHome.isEmpty()) {
            paths << environment.configHome + QLatin1Char('/') + relative;
        }
        paths << environment.home + QStringLiteral("/.config/") + relative;
    } else {
        paths << userConfigDir(environment) + QLatin1Char('/') + relative;
    }
    // qt5ct and qt6ct copy a system-wide file into the user's directory on
    // first use; reading it where it lies comes to the same thing.
    for (const QString &directory : environment.configDirs) {
        paths << directory + QLatin1Char('/') + relative;
    }
    return firstExisting(paths);
}

std::optional<Theme> load(Source source, const Environment &environment, const QPalette &base)
{
    return source == Source::QtEngine ? loadQtEngine(environment, base)
                                      : loadQtct(source, environment, base);
}

std::optional<QPalette> kdeColorScheme(const QString &path, const QPalette &base)
{
    const KdeFile file(path);
    if (!file.isReadable()) {
        return std::nullopt;
    }
    const double contrast =
        0.1 * file.integer(QStringLiteral("KDE"), QStringLiteral("contrast"), 7);

    QPalette palette = base;
    // Tooltips are not part of any window, so they keep their active colours.
    const ColorSet tooltip = readSet(file, QPalette::Active, Set::Tooltip);
    for (const QPalette::ColorGroup state :
         {QPalette::Active, QPalette::Inactive, QPalette::Disabled}) {
        const ColorSet view = readSet(file, state, Set::View);
        const ColorSet window = readSet(file, state, Set::Window);
        const ColorSet button = readSet(file, state, Set::Button);
        const ColorSet selection = readSet(file, state, Set::Selection);

        palette.setColor(state, QPalette::WindowText, window.text);
        palette.setColor(state, QPalette::Window, window.background);
        palette.setColor(state, QPalette::Base, view.background);
        palette.setColor(state, QPalette::Text, view.text);
        palette.setColor(state, QPalette::Button, button.background);
        palette.setColor(state, QPalette::ButtonText, button.text);
        palette.setColor(state, QPalette::Highlight, selection.background);
        palette.setColor(state, QPalette::HighlightedText, selection.text);
        palette.setColor(state, QPalette::ToolTipBase, tooltip.background);
        palette.setColor(state, QPalette::ToolTipText, tooltip.text);
        palette.setColor(state, QPalette::PlaceholderText, view.inactiveText);
        palette.setColor(state, QPalette::Accent, selection.background);

        palette.setColor(state, QPalette::Light, bevel(window.background, Shade::Light, contrast));
        palette.setColor(state, QPalette::Midlight,
                         bevel(window.background, Shade::Midlight, contrast));
        palette.setColor(state, QPalette::Mid, bevel(window.background, Shade::Mid, contrast));
        palette.setColor(state, QPalette::Dark, bevel(window.background, Shade::Dark, contrast));
        palette.setColor(state, QPalette::Shadow,
                         bevel(window.background, Shade::Shadow, contrast));

        palette.setColor(state, QPalette::AlternateBase, view.alternate);
        palette.setColor(state, QPalette::Link, view.link);
        palette.setColor(state, QPalette::LinkVisited, view.visited);
    }
    return palette;
}

std::optional<QPalette> qtctColorScheme(const QString &path, const QPalette &base)
{
    if (!QFileInfo(path).isFile()) {
        return std::nullopt;
    }
    const QSettings settings(path, QSettings::IniFormat);

    // One list per colour group, a colour per role in QPalette's own order.
    const std::pair<QPalette::ColorGroup, const char *> groups[] = {
        {QPalette::Active, "ColorScheme/active_colors"},
        {QPalette::Inactive, "ColorScheme/inactive_colors"},
        {QPalette::Disabled, "ColorScheme/disabled_colors"},
    };
    QPalette palette = base;
    for (const auto &[group, entry] : groups) {
        QStringList names = settings.value(QLatin1String(entry)).toStringList();
        // Written before Qt had the role: PlaceholderText is the text colour
        // at half strength, and Accent is the highlight.
        if (names.size() == QPalette::PlaceholderText) {
            QColor placeholder = QColor::fromString(names.at(QPalette::Text).trimmed());
            placeholder.setAlpha(128);
            names << placeholder.name(QColor::HexArgb);
        }
        if (names.size() == QPalette::Accent) {
            names << names.at(QPalette::Highlight);
        }
        if (names.size() < QPalette::NColorRoles) {
            return std::nullopt;
        }
        for (int role = 0; role < QPalette::NColorRoles; ++role) {
            const QColor color = QColor::fromString(names.at(role).trimmed());
            if (!color.isValid()) {
                return std::nullopt;
            }
            if (role != QPalette::NoRole) {
                palette.setColor(group, QPalette::ColorRole(role), color);
            }
        }
    }
    return palette;
}

bool inAppImage()
{
    static const bool inside = [] {
        if (qEnvironmentVariableIsEmpty("APPIMAGE")) {
            return false;
        }
        // usr/bin/qtmonitor → usr/plugins, as usr/bin/qt.conf says.
        const QString exe = QFileInfo(QStringLiteral("/proc/self/exe")).symLinkTarget();
        return QFileInfo::exists(QFileInfo(exe).dir().filePath(
            QStringLiteral("../plugins/platformthemes/libqxdgdesktopportal.so")));
    }();
    return inside;
}

void setRequestedPlatformTheme(const QString &name)
{
    requestedPlatformTheme() = name;
}

std::optional<Source> requestedSource(const Environment &environment)
{
    const QStringList names = requestedPlatformTheme().split(QLatin1Char(':'), Qt::SkipEmptyParts);
    for (const QString &name : names) {
        const std::optional<Source> named = sourceFromKey(name);
        if (!named) {
            continue;
        }
        QVector<Source> sources{*named};
        if (*named == Source::Qt5ct) {
            sources.prepend(Source::Qt6ct);
        }
        for (const Source source : sources) {
            if (!configFile(source, environment).isEmpty()) {
                return source;
            }
        }
    }
    return std::nullopt;
}

} // namespace hosttheme
