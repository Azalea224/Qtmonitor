# Changelog

Each release's section is its GitHub release notes (`.github/workflows/release.yml`).

## 0.3.3 — 2026-12-20

Works with nvtop 4, shows full process names, and reads the desktop's Qt theme
settings in the AppImage.

### Added
- AppImage: **Preferences → Appearance** can use the settings of qt5ct, qt6ct
  or qtengine. Colors, fonts and the icon theme are read from the tool's own
  files, since its plugin cannot be loaded into the AppImage. Until a choice
  is made, the AppImage starts from the tool `QT_QPA_PLATFORMTHEME` names.
  The tool's widget style (Darkly, Kvantum…) is the one thing a file cannot
  give, and changes made in the tool are picked up at the next start.
- Tooltips that say what each column measures: on the Apps column headers and
  in the header's right-click "Columns" menu. The row menu's actions have
  them too.

### Fixed
- GPU readings with **nvtop 4**: its new JSON output was not understood, so
  NVIDIA cards lost utilization, memory, temperature and their per-process
  figures. Both formats are read now, and cards are matched by PCI address.
- The Memory total above the Apps and Users lists is the system's memory in
  use, the same figure as the Performance view, instead of a sum that counted
  shared memory once per process.
- Process names longer than 15 characters are shown in full
  (`fossilize_replay`, `Plex Media Server`) wherever the executable or the
  command line still has the rest, Android's (Waydroid) names included.

## 0.3.2 — 2026-12-06

### Fixed
- AppImage: when the desktop's Qt theme can't be loaded from inside the
  AppImage (qtengine, KDE's or LXQt's theme plugin, all built against the
  system's Qt), it now uses the bundled portal theme, so it follows the
  desktop's dark/light preference instead of coming up light.

## 0.3.1 — 2026-12-06

Batteries, swap on the Memory page, and a CPU grid that fits the window.

### Added
- **Batteries** in the Performance view: laptop batteries and peripherals
  (headsets, game controllers) from `/sys/class/power_supply`, plus any
  battery only UPower knows about. Charge graph, state, and power, time
  remaining, health and cycle count where the battery reports them. Rows come
  and go as devices connect and disconnect.
- **Swap graph** on the Memory page, with zram details (size, algorithm,
  stored, in RAM, compression ratio) when zram backs swap.

### Changed
- zram used as swap no longer shows up as a disk; it is on the Memory page.
- The per-processor CPU grid picks its column count from the space it has,
  keeping cells close to square and avoiding a half-empty last row, instead
  of a fixed count from the thread count.

## 0.3.0 — 2026-12-06

A new look after Mission Center, two new views, and no KDE Frameworks.

### Added
- **Services** view: systemd units from the system and user managers with
  their state, main PID, and CPU and memory from their cgroup. Filter by
  running, failed or stopped; Start, Stop and Restart (polkit asks for system
  units); a Details dialog with the unit's properties and its last 100 journal
  lines.
- **Apps** view, replacing Processes: processes are grouped into the
  applications they belong to (an `app-*` systemd unit, the parent's app, or
  the executable matched to a desktop entry), in Apps and Processes sections
  with column totals. Stop sends SIGTERM, Force Stop SIGKILL. Details opens an
  application inspector: aggregate use, the main process, and a live process
  tree.
- **Sensors** page: every hwmon chip's temperatures, fans and voltages, plus
  NVIDIA cards, which register no hwmon chip.
- Shared memory and per-process GPU memory columns.
- `--version` and `--help`.
- Release builds: an Arch package and an AppImage, built by CI from a version
  tag.

### Changed
- Mission Center–style window: a header bar with a centred view switcher
  (Performance, Apps, Services, Startup, Users), search, and a main menu with
  Preferences, Keyboard Shortcuts and About.
- Performance: a Devices sidebar with live thumbnails, and one page per device
  with rounded, scrolling-grid graphs in fixed colours per resource, stat
  blocks and details. CPU can show overall or per-core graphs; GPU a selectable
  second graph.
- GPU data comes from `nvtop` where it is installed, merged with sysfs/DRM,
  which still covers every card without it. The nvidia-smi backend is gone.
- Startup and Users use the same list style as Apps and Services; Users shows
  CPU and memory totals.
- Settings are stored with QSettings in `~/.config/qtmonitor/qtmonitor.conf`;
  the old `qtmonitorrc` is migrated once.
- Ending another user's process asks for authorization through `pkexec`, which
  re-checks the process's start time against PID reuse.
- Column layouts now persist between runs.

### Removed
- KDE Frameworks (KConfig, KAuth) and the `qtmonitor_helper` binary.

## 0.2.0 — 2026-08-31

- Every user-facing string is translatable; English catalog embedded.
- Parser tests against fixture `/proc` and `/sys` trees, and CI on Arch.
- AppStream metainfo and `StartupWMClass`.
- The icon is installed by CMake.

## 0.1.0 — 2026-08-26

First release: Processes, Performance, Startup Apps and Users tabs.
