#!/bin/sh
# The AppImage's automated start, as the release workflow runs it in a
# container of each base: no screen (QT_QPA_PLATFORM=offscreen), a session bus
# of its own, and that same empty bus standing in for the system bus, so the
# Services view finds no systemd, as on a system without it.
#
#   packaging/appimage/test.sh APPIMAGE VERSION
#
# It checks that
#   1. every library the files inside need is inside or on this system;
#   2. `--version` says VERSION;
#   3. the window starts, stays up, says nothing of a missing plugin or
#      library, and ends when told to.
# "It starts" is all this says: nothing here draws.
#
# The AppImage unpacks itself to run (APPIMAGE_EXTRACT_AND_RUN): containers
# have no FUSE. Needs dbus-run-session, setsid and ldd.
set -eu

usage="usage: packaging/appimage/test.sh APPIMAGE VERSION"

fail() {
    echo "packaging/appimage/test.sh: FAILED: $*" >&2
    # Nothing of a failed start is left running.
    [ -z "${session-}" ] || kill -s KILL -- "-$session" 2>/dev/null || true
    for log in "$work"/*.log; do
        [ -s "$log" ] || continue
        echo "--- $log" >&2
        cat "$log" >&2
    done
    exit 1
}
# await SECONDS COMMAND...: until the command succeeds.
await() {
    n=$(($1 * 5))
    shift
    while ! "$@"; do
        n=$((n - 1))
        [ "$n" -gt 0 ] || return 1
        sleep 0.2
    done
}
gone() {
    ! kill -0 "$1" 2>/dev/null
}

if [ "${1-}" = --start ]; then
    work=$2 appimage=$3
    # A session of its own, so that all of it can be ended.
    APPIMAGE_EXTRACT_AND_RUN=1 QT_QPA_PLATFORM=offscreen \
        setsid "$appimage" >"$work/start.log" 2>&1 &
    session=$!
    sleep 8
    kill -0 "$session" 2>/dev/null || fail "the window didn't stay up"
    said='Cannot load library|could not find or load|error while loading|No such file'
    said="$said|Failed to create a XKB context"
    if grep -E "$said" "$work/start.log"; then
        fail "the window complained"
    fi
    kill -s TERM -- "-$session" 2>/dev/null || true
    await 10 gone "$session" || fail "the window didn't end when told to"
    exit 0
fi

appimage=$(realpath "${1:?$usage}")
version=${2:?$usage}
for tool in dbus-run-session setsid ldd; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "packaging/appimage/test.sh: $tool not found on PATH" >&2
        exit 1
    }
done
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
# Nothing of the user's: settings, caches and the unpacked AppImage all go
# under the scratch directory.
export HOME="$work/home" XDG_CONFIG_HOME="$work/home/config" XDG_CACHE_HOME="$work/home/cache"
export XDG_DATA_HOME="$work/home/data" XDG_RUNTIME_DIR="$work/run" TMPDIR="$work/tmp"
mkdir -p "$XDG_CONFIG_HOME" "$XDG_CACHE_HOME" "$XDG_DATA_HOME" "$XDG_RUNTIME_DIR" "$TMPDIR"
chmod 700 "$XDG_RUNTIME_DIR"
unset WAYLAND_DISPLAY DISPLAY APPIMAGE APPDIR QT_QPA_PLATFORMTHEME QT_STYLE_OVERRIDE

# 1. Unpacked once, for a look inside.
(cd "$work" && "$appimage" --appimage-extract >/dev/null) || fail "the AppImage didn't unpack"
find "$work/squashfs-root/usr" -type f \( -name '*.so*' -o -path '*/usr/bin/qtmonitor' \) |
    while read -r file; do
        ldd "$file" 2>/dev/null | sed -n "s|^\t\(.*\) => not found|$file needs \1|p"
    done >"$work/missing.log"
[ ! -s "$work/missing.log" ] || fail "libraries that are neither inside nor on this system"

# 2.
said=$(APPIMAGE_EXTRACT_AND_RUN=1 QT_QPA_PLATFORM=offscreen "$appimage" --version 2>"$work/version.log") ||
    fail "--version failed"
[ "$said" = "qtmonitor $version" ] || fail "--version said '$said', not 'qtmonitor $version'"

# 3. On a session bus of its own, which also stands in for the system bus.
dbus-run-session -- sh -c 'DBUS_SYSTEM_BUS_ADDRESS=$DBUS_SESSION_BUS_ADDRESS exec "$@"' sh \
    sh "$0" --start "$work" "$appimage"
echo "packaging/appimage/test.sh: the AppImage starts here ($(ldd --version 2>&1 | head -n 1))"
