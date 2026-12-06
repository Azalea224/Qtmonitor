#!/bin/sh
# Downloads what the AppImage's build needs and the repository doesn't carry,
# each from its own project and at a pinned version:
#
#   DIR/qt/<version>/gcc_64   Qt, from Qt's own builds, through aqtinstall
#                             (PyPI), with the Linguist tools the build needs
#   DIR/appimagetool          the AppImage project's packer
#   DIR/runtime               its static type-2 runtime: no libfuse2 needed
#
#   packaging/appimage/fetch.sh DIR
#
# Every file is checked against the sha256 written here; Qt's archives are
# checked by aqtinstall against the checksums on Qt's server. What is already
# in DIR and passes is kept, so DIR can be a cache. Needs curl, sha256sum and
# pipx.
set -eu

usage="usage: packaging/appimage/fetch.sh DIR"
mkdir -p "${1:?$usage}"
dir=$(cd "$1" && pwd)

QT_VERSION=6.12.1
AQT_VERSION=3.3.0

APPIMAGETOOL_URL=https://github.com/AppImage/appimagetool/releases/download/1.9.1/appimagetool-x86_64.AppImage
APPIMAGETOOL_SHA256=ed4ce84f0d9caff66f50bcca6ff6f35aae54ce8135408b3fa33abfc3cb384eb0
RUNTIME_URL=https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64
RUNTIME_SHA256=2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d

for tool in curl sha256sum pipx; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "packaging/appimage/fetch.sh: $tool not found on PATH" >&2
        exit 1
    }
done

# Whether FILE is there with the checksum SHA256.
has() {
    [ -f "$1" ] && echo "$2  $1" | sha256sum -c --status -
}

# get URL FILE SHA256: downloads unless FILE is there and right, and fails on
# anything else than the pinned bytes.
get() {
    has "$2" "$3" && return 0
    mkdir -p "$(dirname "$2")"
    curl -fsSL --retry 3 -o "$2.part" "$1"
    if ! has "$2.part" "$3"; then
        echo "packaging/appimage/fetch.sh: $1 isn't the file pinned here (sha256)" >&2
        rm -f "$2.part"
        exit 1
    fi
    mv "$2.part" "$2"
}

get "$APPIMAGETOOL_URL" "$dir/appimagetool" "$APPIMAGETOOL_SHA256"
chmod +x "$dir/appimagetool"
get "$RUNTIME_URL" "$dir/runtime" "$RUNTIME_SHA256"

qt=$dir/qt/$QT_VERSION/gcc_64
if [ ! -x "$qt/bin/qmake" ] || [ ! -x "$qt/bin/lrelease" ] || [ ! -e "$qt/lib/libQt6Svg.so.$QT_VERSION" ] ||
    [ ! -e "$qt/lib/libQt6Qml.so.$QT_VERSION" ]; then
    PIPX_HOME=$dir/pipx PIPX_BIN_DIR=$dir/pipx/bin pipx install --force "aqtinstall==$AQT_VERSION"
    # Base (Widgets, D-Bus, Network), SVG, Wayland, Qt's own ICU, the Linguist
    # tools that embed the translations (lrelease links Qt Qml, so
    # Declarative comes for the build, not for inside), and Qt's own
    # translations; no documentation or examples.
    "$dir/pipx/bin/aqt" install-qt linux desktop "$QT_VERSION" linux_gcc_64 \
        --archives qtbase qtdeclarative qtsvg qtwayland icu qttools qttranslations \
        --outputdir "$dir/qt"
fi
[ -x "$qt/bin/lrelease" ] || {
    echo "packaging/appimage/fetch.sh: Qt $QT_VERSION came without lrelease" >&2
    exit 1
}
echo "$qt"
