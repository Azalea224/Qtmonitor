#!/bin/sh
# Builds Qtmonitor for a package and installs it into a staging directory.
#
#   packaging/build.sh build [PREFIX]            configure and build
#   packaging/build.sh install DESTDIR [PREFIX]  install under DESTDIR/PREFIX
#
# PREFIX is /usr unless given. The build goes into $QTMONITOR_BUILD_DIR
# (build/package in the tree by default). $CMAKE_BUILD_TYPE is passed on only
# when it is set: the PKGBUILDs set None (makepkg's own flags) and the
# AppImage Release, and the project itself has no default on purpose.
# $QTMONITOR_CMAKE_ARGS, split at spaces, are more options for CMake, after
# these: the AppImage's (packaging/appimage/build.sh).
set -eu

top=$(cd "$(dirname "$0")/.." && pwd)
out=${QTMONITOR_BUILD_DIR:-$top/build/package}
usage="usage: packaging/build.sh build [PREFIX] | install DESTDIR [PREFIX]"

case ${1-} in
build)
    prefix=${2:-/usr}
    generator=
    if command -v ninja >/dev/null 2>&1; then
        generator=Ninja
    fi
    cmake -S "$top" -B "$out" ${generator:+-G "$generator"} \
        ${CMAKE_BUILD_TYPE+-DCMAKE_BUILD_TYPE="$CMAKE_BUILD_TYPE"} \
        -DQTMONITOR_BUILD_TESTS=OFF -DCMAKE_INSTALL_PREFIX="$prefix" \
        ${QTMONITOR_CMAKE_ARGS-}
    cmake --build "$out"
    ;;
install)
    dest=${2:?$usage}
    case $dest in
    /*) ;;
    *) dest=$PWD/$dest ;;
    esac
    prefix=${3:-/usr}
    DESTDIR=$dest cmake --install "$out"
    install -Dm644 "$top/LICENSE" "$dest$prefix/share/licenses/qtmonitor/LICENSE"
    install -Dm644 "$top/README.md" "$dest$prefix/share/doc/qtmonitor/README.md"
    install -Dm644 "$top/CHANGELOG.md" "$dest$prefix/share/doc/qtmonitor/CHANGELOG.md"
    # What CI and the packages rely on being there.
    for f in bin/qtmonitor share/applications/org.qtmonitor.app.desktop \
        share/metainfo/org.qtmonitor.app.metainfo.xml \
        share/icons/hicolor/scalable/apps/qtmonitor.svg; do
        [ -f "$dest$prefix/$f" ] || {
            echo "packaging/build.sh: the install has no $prefix/$f" >&2
            exit 1
        }
    done
    ;;
*)
    echo "$usage" >&2
    exit 2
    ;;
esac
