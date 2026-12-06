#pragma once

#include <QColor>

// Fixed per-resource graph colours, the values Mission Center uses
// (src/performance_page/mod.rs). They are the one place the app does not
// take its colours from the palette: a resource keeps its colour across the
// sidebar, its page and every theme, which is what lets a reader find "the
// blue one" at a glance. Each is mid-luminance, so it reads on light and dark
// backgrounds alike; window, base and text colours still follow the system.
namespace resourcecolors {

inline QColor cpu() { return QColor(0x1c, 0x71, 0xd8); }
inline QColor memory() { return QColor(0x62, 0xa0, 0xea); }
// Mission Center draws the memory composition bar in the disk green.
inline QColor memoryComposition() { return QColor(0x26, 0xa2, 0x69); }
inline QColor disk() { return QColor(0x26, 0xa2, 0x69); }
inline QColor network() { return QColor(0xdc, 0x8a, 0xdd); }
inline QColor gpu() { return QColor(0xf6, 0x61, 0x51); }
inline QColor sensors() { return QColor(0x81, 0x3d, 0x9c); }
inline QColor battery() { return QColor(0x57, 0xe3, 0x89); }

} // namespace resourcecolors
