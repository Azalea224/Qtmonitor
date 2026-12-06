#!/bin/sh
# Prepares a bare container for the AppImage's build or for its automated
# start, as root, so that the release workflow and a run by hand (podman.sh)
# install the same things. Not for a desktop: there all of it is installed
# already, or is the user's to install.
#
#   packaging/appimage/hosts.sh build   on Ubuntu 24.04: what fetch.sh and
#                                       build.sh need
#   packaging/appimage/hosts.sh start   on any of the bases: what test.sh
#                                       needs
#
# "start" installs only what every desktop of that base has anyway, which is
# what the AppImage leaves to the system (build.sh, `host_owns`): the OpenGL,
# EGL, DRM, Wayland, X11, fontconfig, FreeType, zlib and D-Bus libraries, and
# the keyboard layouts. Then a private session bus (dbus-run-session) and
# setsid for test.sh. The packages are picked by the package manager on PATH.
set -eu

usage="usage: packaging/appimage/hosts.sh build | start"
die() {
    echo "packaging/appimage/hosts.sh: $*" >&2
    exit 1
}

apt() {
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -q
    apt-get install -y -q --no-install-recommends "$@"
}

case ${1-} in
build)
    command -v apt-get >/dev/null 2>&1 || die "the build is made on Ubuntu 24.04"
    # Tools; the headers Qt's own name; and the libraries Qt's are linked
    # with, of which build.sh puts inside what isn't the system's to give.
    apt ca-certificates curl pipx file patchelf desktop-file-utils \
        build-essential cmake ninja-build \
        libgl-dev libegl-dev libvulkan-dev libwayland-dev libxkbcommon-dev \
        libfontconfig1 libfreetype6 libdbus-1-3 libglib2.0-0t64 libzstd1 zlib1g \
        libx11-6 libx11-xcb1 libxkbcommon-x11-0 libxcb1 libxcb-cursor0 libxcb-icccm4 \
        libxcb-image0 libxcb-keysyms1 libxcb-randr0 libxcb-render0 libxcb-render-util0 \
        libxcb-shape0 libxcb-shm0 libxcb-sync1 libxcb-util1 libxcb-xfixes0 libxcb-xkb1 \
        libgssapi-krb5-2 libbrotli1
    ;;
start)
    if command -v apt-get >/dev/null 2>&1; then
        apt ca-certificates util-linux dbus-daemon dbus-bin xkb-data \
            libgl1 libegl1 libdrm2 libwayland-client0 libwayland-cursor0 libwayland-egl1 \
            libx11-6 libx11-xcb1 libxcb1 libfontconfig1 libfreetype6 zlib1g libdbus-1-3
    elif command -v dnf >/dev/null 2>&1; then
        dnf -y install util-linux dbus-daemon dbus-tools xkeyboard-config \
            libglvnd-glx libglvnd-egl libdrm libwayland-client libwayland-cursor \
            libwayland-egl libX11 libX11-xcb libxcb fontconfig freetype zlib-ng-compat dbus-libs
    elif command -v pacman >/dev/null 2>&1; then
        pacman -Syu --noconfirm --needed util-linux dbus xkeyboard-config \
            libglvnd libdrm wayland libx11 libxcb fontconfig freetype2 zlib
    else
        die "no apt-get, dnf or pacman on PATH"
    fi
    ;;
*)
    echo "$usage" >&2
    exit 2
    ;;
esac
