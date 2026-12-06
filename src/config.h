#pragma once

#include <QSettings>

// The one settings store: ~/.config/qtmonitor/qtmonitor.conf, via QSettings.
//
// Groups and keys are the ones the KConfig era used ("General",
// "MainWindow", "Processes"), so code reading them did not change shape.
namespace config {

// The shared QSettings instance. On first use it imports the preferences of
// an earlier, KConfig-based version (see migrateFromKConfig) exactly once.
QSettings &store();

// Copies the scalar preferences out of the old ~/.config/qtmonitorrc into
// `target`, unless `target` has already been migrated. Returns whether
// anything was copied. Byte-array values (window geometry, column layout)
// are left behind on purpose: KConfig escapes bytes in its own format, and
// a misread geometry blob is worse than a default window size.
//
// Exposed with explicit paths for the tests; store() calls it with the real
// ones.
bool migrateFromKConfig(const QString &kconfigPath, QSettings &target);

} // namespace config
