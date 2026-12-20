# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

Qtmonitor is a Qt6 Widgets (C++17) resource and task monitor for Linux with a Windows Task Manager–style layout. Target distro is Arch, but it must run correctly on **any DE/WM** (Plasma, GNOME, LXQt, Hyprland, Niri, sway…).

`DEVNOTES.md` (gitignored, local-only) holds the detailed project history, settled design decisions, current status and a full file map; `ROADMAP.md` (also gitignored) holds the release plan. Read the relevant DEVNOTES section before changing a feature area. Keep its status/file map updated when work lands.

## Commands

```bash
cmake -B build -G Ninja -DQTMONITOR_BUILD_TESTS=ON   # tests are OFF by default
cmake --build build
./build/qtmonitor
ctest --test-dir build --output-on-failure
```

- Single test binary: `ctest --test-dir build -R providers` (or `-R processmodel`).
- Single test function (QTest): `QT_QPA_PLATFORM=offscreen ./build/tests/tst_providers cpuDerivesPerCoreUtilisation`; `-functions` lists them.
- After adding/changing any user-facing string: `cmake --build build --target update_translations`. CI regenerates `translations/` and fails on any diff.
- GUI checks run only in a headless sway, never on the live desktop: `tests/tools/headless.fish start`, then `run env QT_QPA_PLATFORM=wayland $PWD/build/qtmonitor`, `shot out.png`, `click X Y`, `seq move X Y right wait 400 …` (one pointer for a context menu or a tooltip), `stop` (1280×800 output; see the script header).
- No `CMAKE_BUILD_TYPE` default and no `-march` flags on purpose — both were tried and reverted at the user's request; don't re-add them.
- New source files must be added explicitly to `qt_add_executable` in `CMakeLists.txt` (and to `tests/CMakeLists.txt` if a test needs them).

CI (`.github/workflows/ci.yml`) runs in an `archlinux:base-devel` container: build+test, a staged install through `packaging/build.sh` (which fails on a missing binary/desktop/metainfo/icon), `desktop-file-validate` + `appstreamcli validate` + `packaging/version.sh`, and the translation-freshness gate.

## Packaging and releases

Modelled on zx-player's pipeline. `.github/workflows/release.yml` runs on a version tag (`0.3.0` or `v0.3.0`) or by hand: source tarball → Arch package (`archlinux:latest`) and AppImage (`ubuntu:24.04`) → AppImage start test on Ubuntu 24.04, Debian 13, Fedora 44 and Arch → `gh release create` with SHA256SUMS and the CHANGELOG section as notes. The AppImage joins the release only if every start passed.

- The version lives in `project()` in `CMakeLists.txt` and must be repeated in `packaging/arch/PKGBUILD`'s `pkgver`, the newest `<release>` in the metainfo, and a `## X.Y.Z` section of `CHANGELOG.md`; `sh packaging/version.sh [TAG]` checks all four. `qtmonitor --version` prints `qtmonitor X.Y.Z`, which the AppImage build and test compare.
- `packaging/build.sh build|install` is the one build path for every package. It passes `CMAKE_BUILD_TYPE` only when set: the PKGBUILDs use `None` (makepkg's flags, plus `-DCMAKE_SKIP_INSTALL_RPATH=ON` because Qt's CMake adds `$ORIGIN`), the AppImage `Release`.
- Arch: `packaging/arch/build.sh TARBALL OUTDIR` (makepkg on the release tarball); `packaging/arch/qtmonitor-git/PKGBUILD` builds the newest commit.
- AppImage: `packaging/appimage/podman.sh OUTDIR [build|start|all]` runs the release jobs locally in podman (`QTMONITOR_SOURCE=worktree` to build uncommitted changes); Qt 6.12.1 comes from aqtinstall, everything else is sha256-pinned in `fetch.sh`. The plugin list and the `host_owns` library skip-list in `appimage/build.sh` decide what goes inside — no linuxdeploy. Smoke-test a built AppImage on Wayland in the headless sway too: the containers only prove offscreen.

## Architecture

**Data flow:** providers (`src/providers/`) → `Sampler` (`src/sampler.*`) → tab pages (`src/tabs/`).

- **Providers** read `/proc` and `/sys` directly; no daemon. Each takes a `root` string prepended to every path (empty in the app, a temp dir seeded from `tests/fixtures/` in tests). Rate calculations are counter deltas divided by an interval *passed in*, not measured, so tests assert exact values. Preserve this injectable-root pattern for any new parser.
- **Sampler** is the single `QTimer` behind everything; it emits `cpuSampled`/`memorySampled`/`gpuSampled`/`diskSampled`/`networkSampled`/`processesSampled`. Sampling is gated by visibility: `setProcessSamplingEnabled` (Apps + Users), `setResourceSamplingEnabled` (Performance) and `setServiceSamplingEnabled` (Services). It also merges GPU-backend sensors (`gpusensors`) into hwmon sensors.
- **GPU:** `GpuRegistry` merges two backends by PCI address. `DrmGpuProvider` (sysfs + DRM fdinfo for amdgpu/i915/xe) lists every card. `NvtopGpuProvider` reads a long-lived `nvtop -l` JSON stream (both formats: nvtop ≤3's arrays of unit-suffixed strings, and nvtop 4's RS-framed `nvtop_snapshot_format_version: 1` objects in SI units) and is primary: its devices are matched onto DRM cards (by PCI address from nvtop 4 on; before that vendor, then name words, then order), its fields win and DRM fills the unknown ones (`gpumerge::overlay`). Per-process shares come from exactly one backend per card. Values that can't be read show `—`, never a fake `0`.
- **Processes:** `ProcessProvider` scans `/proc`; `providers/appidentity` then assigns each of the user's processes to an app (an `app-*` systemd unit first, else inherited from its parent, else its exe matched to a `.desktop` entry). `ProcessModel` is a three-level tree — two fixed section rows (Apps, Processes) → app or same-name groups → processes — diffed at every level rather than reset, with `ProcessFilterProxy` for search/kernel-thread filter/raw-value sorting (sections pinned, never matched themselves). Header totals come from `ProcessModel::TotalRole`; the Memory total is the system's memory in use (`ProcessSnapshot::memUsedBytes`, the figure Performance shows), not the sum of the rows' RSS. Names the kernel cut at 15 bytes are completed from the exe and arguments by `providers/processname`. CPU% is share of *total* capacity (Task Manager style).
- **UI:** Mission Center–style shell. `MainWindow` = `HeaderBar` (sidebar toggle · centred `PillButton` view switcher · search · main menu) over a `QStackedWidget` of views: Performance, Apps (`AppsPage`: `ViewHeading` + `FramedTree`, Details opens the modal `AppInspector`), Services (`ServicesPage`: systemd units from both buses via async Qt DBus — `ServiceProvider` → `ServiceModel`; Details opens `ServiceInspector` with the journal), Startup, Users. Every list view is a `ViewHeading` over a `FramedTree`; the column that soaks up spare width is set with `FramedTreeView::setStretchColumn(column, minimum)`, never `QHeaderView::Stretch` (no floor). Sampler gating is per view (`View::needsProcesses/needsResources/needsServices`), never by index. Views implementing `tabs/searchable.h` get the header's search text. Header icons are painted (`glyphicons.*`) in the palette's text colour, not loaded from an icon theme. Shortcuts: Alt+1…N, F9, Ctrl+F, Esc, Ctrl+, Ctrl+?, Ctrl+Q; holding Ctrl pauses sampling. The resource sidebar lives *only* inside Performance; a full-app sidebar was tried and rejected. Performance = a "Devices" column of `SummaryRow`s plus one page per device, each a `ResourcePage` subclass (title/device name, graph column, stat blocks and details via `add*()`; details drop under the graphs below 760px).
- **Graphs** are custom-painted (`HistoryGraph`, `MiniGraph`) in Mission Center's style: rounded frame, scrolling grid, fill, dashed secondary series, and `HistoryGraph::Caption` for the live title/maximum captions; Qt Charts was explicitly rejected. Graph colours are fixed per resource (`tabs/resourcecolors.h`); everything else derives from the palette. `tabs/theming.h` has the type scale, the pill highlight, secondary text and contrast checks.
- **Settings:** `Settings` singleton over `config::store()` (QSettings, `~/.config/qtmonitor/qtmonitor.conf`; scalar prefs migrated once from the old KConfig `qtmonitorrc`). `SettingsDialog` is modeless and applies live. In the AppImage only, the appearance choices include qt5ct, qt6ct and qtengine: their plugins can't be loaded there, so `hosttheme` reads their settings files (palette, fonts, icon theme; the KDE colour-scheme arithmetic is reimplemented, no KF6). Elsewhere those choices count as "Follow the desktop" (`Settings::effectiveTheme()`).
- **Privileged actions:** own processes are signalled with plain `kill()`. Only on EPERM does `ProcessControl::sendPrivileged()` escalate: `pkexec /bin/sh -c <fixed script> sh PID STARTTIME TERM|KILL`. The script is a constant, arguments are validated on both sides (PID > 1, TERM/KILL only) and it re-checks the process start time against PID reuse. The host's `/bin/sh` is used because root cannot read into a user's AppImage FUSE mount.

## Hard constraints

- Nothing may assume Plasma or Breeze. Icons via `QIcon::fromTheme()` with bundled `.qrc` fallbacks; theming follows the platform theme/palette, manual dark/light override only via `QPalette`. No KSysGuard, Plasma applets or `KNotification`; tray (if ever) via `QSystemTrayIcon`.
- No KDE Frameworks: the app is pure Qt6 so the Arch package and the AppImage behave the same. KConfig, KAuth and KDesktopFile were replaced by QSettings, pkexec and `DesktopFile`; don't re-add a KF6 dependency without discussing it.
- Zero optional dependencies is a feature. Optional tools (`nvtop`, `systemctl`, `journalctl`) are resolved once via `optionaltools`; if missing, hide the section with an inline hint — never crash.
- Every user-facing string goes through `tr()`; `.qm` files are embedded at `:/i18n`.
- Linux-native naming over Windows mimicry (real SIGTERM/SIGKILL names, nice values shown).
