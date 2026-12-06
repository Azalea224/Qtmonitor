#pragma once

#include <QColor>
#include <QFont>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QRectF>

#include <cmath>

// Shared palette helpers. Secondary/dimmed text: NEVER use QPalette::Dark
// (near-black, invisible on dark themes) — derive the tint from WindowText
// at reduced alpha, legible on any theme.
namespace theming {

inline QColor secondaryTextColor(const QPalette &pal)
{
    QColor color = pal.color(QPalette::WindowText);
    color.setAlpha(160); // ~63% opacity: clearly dimmed, still readable
    return color;
}

// WCAG relative luminance, and the contrast ratio built from it. Used to
// check a palette's own choices rather than trusting them: a theme is free to
// hand back a HighlightedText that does not contrast with the Highlight the
// view actually paints.
inline double relativeLuminance(const QColor &color)
{
    auto channel = [](double value) {
        value /= 255.0;
        return value <= 0.03928 ? value / 12.92
                                : std::pow((value + 0.055) / 1.055, 2.4);
    };
    return 0.2126 * channel(color.red()) + 0.7152 * channel(color.green())
        + 0.0722 * channel(color.blue());
}

inline double contrastRatio(const QColor &a, const QColor &b)
{
    const double la = relativeLuminance(a);
    const double lb = relativeLuminance(b);
    return (qMax(la, lb) + 0.05) / (qMin(la, lb) + 0.05);
}

// Returns `preferred` when it is actually readable on `background`, and plain
// black or white otherwise. Respects the theme's intent where the theme is
// right, and refuses to render invisible text where it is not.
inline QColor legibleOn(const QColor &background, const QColor &preferred,
                        double minimumRatio = 3.0)
{
    if (contrastRatio(background, preferred) >= minimumRatio) {
        return preferred;
    }
    return relativeLuminance(background) > 0.18 ? QColor(Qt::black) : QColor(Qt::white);
}

// Applies the secondary tint to a label. The label keeps a copied palette,
// so call again (or re-tint) on PaletteChange.
inline void markSecondary(QLabel *label, const QPalette &pal)
{
    QPalette labelPal = label->palette();
    labelPal.setColor(QPalette::WindowText, secondaryTextColor(pal));
    label->setPalette(labelPal);
}

// Type scale, after libadwaita's classes as Mission Center uses them. Sizes
// are relative to the application font, so they follow the user's font
// setting rather than assuming a pixel size.
inline QFont scaledFont(const QFont &base, double factor, int weight)
{
    QFont font = base;
    if (font.pointSizeF() > 0) {
        font.setPointSizeF(font.pointSizeF() * factor);
    } else {
        font.setPixelSize(qRound(font.pixelSize() * factor));
    }
    font.setWeight(QFont::Weight(weight));
    return font;
}

// Small explanatory text under or beside a value ("Utilization over 60
// seconds").
inline QFont captionFont(const QFont &base)
{
    return scaledFont(base, 0.82, QFont::Normal);
}

// Page title ("CPU", "3 Running Apps").
inline QFont title1Font(const QFont &base)
{
    return scaledFont(base, 1.8, QFont::ExtraBold);
}

// Secondary heading: device name beside a page title, sidebar row heading,
// big stat values.
inline QFont title3Font(const QFont &base)
{
    return scaledFont(base, 1.25, QFont::Bold);
}

inline QFont headingFont(const QFont &base)
{
    return scaledFont(base, 1.0, QFont::Bold);
}

// Tints for the rounded "pill" behind a hovered or selected item. Derived
// from WindowText at low alpha rather than from Highlight, so the pill is a
// quiet darkening on light themes and a quiet lightening on dark ones,
// whatever accent the theme picked.
enum class PillState { Hover, Selected, Pressed };

inline QColor pillColor(const QPalette &pal, PillState state)
{
    QColor color = pal.color(QPalette::WindowText);
    switch (state) {
    case PillState::Hover:
        color.setAlpha(18);
        break;
    case PillState::Selected:
        color.setAlpha(32);
        break;
    case PillState::Pressed:
        color.setAlpha(46);
        break;
    }
    return color;
}

constexpr double kPillRadius = 8.0;

inline void paintPill(QPainter &painter, const QRectF &rect, const QPalette &pal,
                      PillState state)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(pillColor(pal, state));
    painter.drawRoundedRect(rect, kPillRadius, kPillRadius);
    painter.restore();
}

} // namespace theming
