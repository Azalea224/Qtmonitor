#pragma once

#include <QIcon>

// Small symbolic icons for the header bar, painted rather than loaded.
//
// Icon themes disagree about which symbolic names exist, and a theme's
// monochrome icons are drawn in a fixed colour that can vanish against a
// dark palette outside the desktop that shipped them. These are drawn at
// paint time in the current palette's text colour, so they stay legible
// under any theme, any DE, and the app's own light/dark override, and need
// no icon theme at all.
enum class Glyph {
    Menu,
    Search,
    Sidebar,
    Performance,
    Apps,
    Services,
    Startup,
    Users,
};

QIcon glyphIcon(Glyph glyph);
