#!/bin/sh
# Builds the AppImage, as the release workflow does: Qtmonitor with the Qt and
# the packer that fetch.sh downloaded into DEPS, on the oldest system it is to
# run on (Ubuntu 24.04, for its glibc 2.39).
#
#   packaging/appimage/build.sh VERSION DEPS OUTDIR
#
# OUTDIR gets qtmonitor-VERSION-x86_64.AppImage. Needs cmake, a C++ compiler,
# readelf, patchelf and the headers Qt's own are built on (OpenGL, EGL,
# Vulkan, Wayland, xkbcommon); hosts.sh has Ubuntu's packages for them.
#
# No linuxdeploy: what goes inside is decided here. Qt's libraries, the
# plugins the window uses, and every library those need, except the ones that
# belong to the system the AppImage runs on (`host_owns`).
set -eu

usage="usage: packaging/appimage/build.sh VERSION DEPS OUTDIR"
top=$(cd "$(dirname "$0")/../.." && pwd)
version=${1:?$usage}
deps=$(cd "${2:?$usage}" && pwd)
mkdir -p "${3:?$usage}"
out=$(cd "$3" && pwd)
app=org.qtmonitor.app
build=${QTMONITOR_BUILD_DIR:-$top/build/appimage}

die() {
    echo "packaging/appimage/build.sh: $*" >&2
    exit 1
}
for tool in cmake readelf ldconfig patchelf; do
    command -v "$tool" >/dev/null 2>&1 || die "$tool not found on PATH"
done
qt=$(echo "$deps"/qt/*/gcc_64)
[ -x "$qt/bin/qmake" ] || die "no Qt in $deps/qt (packaging/appimage/fetch.sh puts it there)"
qt_version=$(basename "$(dirname "$qt")")
for f in appimagetool runtime; do
    [ -f "$deps/$f" ] || die "no $deps/$f (packaging/appimage/fetch.sh puts it there)"
done

appdir=$build/AppDir
rm -rf "$appdir"
mkdir -p "$appdir"

# Qtmonitor, as every package gets it, optimised, and finding the Qt beside
# it by its own path.
export QTMONITOR_BUILD_DIR="$build/qtmonitor"
export CMAKE_PREFIX_PATH="$qt"
# shellcheck disable=SC2016
CMAKE_BUILD_TYPE=Release QTMONITOR_CMAKE_ARGS='-DCMAKE_INSTALL_RPATH=$ORIGIN/../lib' \
    sh "$top/packaging/build.sh" build /usr
sh "$top/packaging/build.sh" install "$appdir" /usr

# What an AppImage has at its top: where it starts, its launcher entry (which
# names the binary, not a path) and its icon.
install -m755 "$top/packaging/appimage/AppRun" "$appdir/AppRun"
grep -qx 'Exec=qtmonitor' "$appdir/usr/share/applications/$app.desktop" ||
    die "the desktop entry doesn't start plain 'qtmonitor'"
cp "$appdir/usr/share/applications/$app.desktop" "$appdir/$app.desktop"
cp "$appdir/usr/share/icons/hicolor/scalable/apps/qtmonitor.svg" "$appdir/qtmonitor.svg"
ln -s qtmonitor.svg "$appdir/.DirIcon"

# Qt's plugins: only the ones the window can use. It is a client of the
# desktop (Wayland or X11, and offscreen for the automated start); the file
# dialog would be the desktop's through its portal; its icons are SVGs.
plugins="
platforms/libqwayland.so
platforms/libqxcb.so
platforms/libqoffscreen.so
xcbglintegrations/libqxcb-egl-integration.so
xcbglintegrations/libqxcb-glx-integration.so
wayland-graphics-integration-client/libqt-plugin-wayland-egl.so
wayland-shell-integration/libxdg-shell.so
wayland-decoration-client/libbradient.so
platformthemes/libqxdgdesktopportal.so
platforminputcontexts/libcomposeplatforminputcontextplugin.so
platforminputcontexts/libibusplatforminputcontextplugin.so
imageformats/libqsvg.so
imageformats/libqjpeg.so
imageformats/libqgif.so
imageformats/libqico.so
iconengines/libqsvgicon.so
"
for p in $plugins; do
    [ -f "$qt/plugins/$p" ] || die "Qt $qt_version has no plugin $p"
    mkdir -p "$appdir/usr/plugins/$(dirname "$p")"
    cp "$qt/plugins/$p" "$appdir/usr/plugins/$p"
done

# Qt's own translations of the text it draws itself (dialog buttons), which
# main.cpp loads from QLibraryInfo's translations path.
mkdir -p "$appdir/usr/translations"
find "$qt/translations" -maxdepth 1 -name 'qtbase_*.qm' -exec cp {} "$appdir/usr/translations/" \;

# Where the Qt inside finds both, whatever the binary is started as.
printf '[Paths]\nPrefix = ..\nPlugins = plugins\nTranslations = translations\n' \
    >"$appdir/usr/bin/qt.conf"

# Libraries. The system the AppImage runs on owns the C and C++ run time, the
# graphics drivers' side (OpenGL, EGL, Vulkan, DRM), its display server's
# (Wayland, X11's core), its fonts' (fontconfig, FreeType) and D-Bus's: one
# from here would be older than what theirs are built for. Every desktop has
# them. Everything else a bundled file needs comes along, Qt's own from Qt and
# the rest from the build system.
host_owns() {
    case $1 in
    ld-linux-x86-64.so.* | libc.so.* | libm.so.* | libdl.so.* | libpthread.so.* | librt.so.* | \
        libresolv.so.* | libutil.so.* | libstdc++.so.* | libgcc_s.so.* | \
        libGL.so.* | libEGL.so.* | libOpenGL.so.* | libGLX.so.* | libGLdispatch.so.* | \
        libvulkan.so.* | libdrm.so.* | libgbm.so.* | libwayland-*.so.* | \
        libX11.so.* | libX11-xcb.so.* | libxcb.so.* | \
        libfontconfig.so.* | libfreetype.so.* | libz.so.* | libdbus-1.so.*)
        return 0
        ;;
    esac
    return 1
}
# The file of a library by its name: Qt's, or the build system's.
library() {
    if [ -e "$qt/lib/$1" ]; then
        echo "$qt/lib/$1"
    else
        ldconfig -p | awk -v n="$1" '$1 == n && /x86-64/ { print $NF; exit }'
    fi
}
needed() {
    readelf -d "$1" 2>/dev/null | sed -n 's/.*(NEEDED).*\[\(.*\)\]/\1/p'
}
mkdir -p "$appdir/usr/lib"
: >"$build/host-libraries"
todo=$(find "$appdir/usr/bin/qtmonitor" "$appdir/usr/plugins" -type f \
    \( -name qtmonitor -o -name '*.so' \))
while [ -n "$todo" ]; do
    next=
    for file in $todo; do
        for lib in $(needed "$file"); do
            if host_owns "$lib"; then
                echo "$lib" >>"$build/host-libraries"
                continue
            fi
            [ -e "$appdir/usr/lib/$lib" ] && continue
            from=$(library "$lib")
            [ -n "$from" ] || die "$lib, which $file needs, is nowhere on this system"
            cp -L "$from" "$appdir/usr/lib/$lib"
            chmod 644 "$appdir/usr/lib/$lib"
            # Qt's own look beside themselves for what they need; the build
            # system's must be told to.
            case $from in
            "$qt/"*) ;;
            *) patchelf --set-rpath '$ORIGIN' "$appdir/usr/lib/$lib" ;;
            esac
            next="$next $appdir/usr/lib/$lib"
        done
    done
    todo=$next
done
sort -u -o "$build/host-libraries" "$build/host-libraries"

# The binary as it will run, with only what is inside and the system's own.
built=$(QT_QPA_PLATFORM=offscreen "$appdir/usr/bin/qtmonitor" --version) ||
    die "the binary inside doesn't start"
[ "$built" = "qtmonitor $version" ] || die "the binary says '$built', not 'qtmonitor $version'"

# Licences: what else is inside, with where it came from.
licenses=$appdir/usr/share/licenses/qtmonitor
{
    echo "Inside this AppImage, besides Qtmonitor itself (LICENSE):"
    echo
    echo "Qt $qt_version, the libraries and plugins under usr/, and its translations,"
    echo "unchanged from Qt's own builds (download.qt.io), under the LGPL-3.0-only;"
    echo "the source is at"
    echo "https://download.qt.io/official_releases/qt/${qt_version%.*}/$qt_version/"
    echo
    echo "Libraries of the system it was built on, unchanged, in usr/lib, each"
    echo "under its own licence (copyright/ has the build system's notes for them,"
    echo "where it has any):"
    for lib in "$appdir"/usr/lib/*; do
        [ -e "$qt/lib/$(basename "$lib")" ] || echo "  $(basename "$lib")"
    done
} >"$licenses/BUNDLED.txt"
# Debian's and Ubuntu's copyright files, where the build system is one.
if command -v dpkg-query >/dev/null 2>&1; then
    for lib in "$appdir"/usr/lib/*; do
        name=$(basename "$lib")
        [ -e "$qt/lib/$name" ] && continue
        package=$(dpkg-query -S "*/$name" 2>/dev/null | head -n 1 | cut -d : -f 1)
        if [ -n "$package" ] && [ -f "/usr/share/doc/$package/copyright" ]; then
            mkdir -p "$licenses/copyright"
            cp "/usr/share/doc/$package/copyright" "$licenses/copyright/$package"
        fi
    done
fi

# Packed with the static runtime, which needs no libfuse2 on the system.
# appimagetool is an AppImage itself: unpacked to run, for where the build has
# no FUSE.
image=$out/qtmonitor-$version-x86_64.AppImage
rm -f "$image"
ARCH=x86_64 APPIMAGE_EXTRACT_AND_RUN=1 "$deps/appimagetool" --no-appstream \
    --runtime-file "$deps/runtime" "$appdir" "$image"
[ -s "$image" ] || die "appimagetool made no $image"
echo "$image"
