#!/bin/sh
# Builds the Arch package from the release's source tarball, as the release
# workflow does: makepkg, as a user of its own when run as root, with the
# build's needs installed beforehand. Beside the package goes the PKGBUILD
# with the tarball's checksum filled in.
#
#   packaging/arch/build.sh TARBALL OUTDIR [PKGREL]
#
# PKGREL (the PKGBUILD's unless given) is raised for a rebuild of the same
# version.
set -eu

usage="usage: packaging/arch/build.sh TARBALL OUTDIR [PKGREL]"
here=$(cd "$(dirname "$0")" && pwd)
tarball=$(realpath "${1:?$usage}")
mkdir -p "${2:?$usage}"
out=$(cd "$2" && pwd)
rel=${3:-$(sed -n 's/^pkgrel=//p' "$here/PKGBUILD")}
case $rel in
'' | *[!0-9]*)
    echo "packaging/arch/build.sh: PKGREL must be a number, not '$rel'" >&2
    exit 2
    ;;
esac

work=$(mktemp -d)
cp "$here/PKGBUILD" "$tarball" "$work/"
sum=$(sha256sum "$tarball" | cut -d ' ' -f 1)
sed -i -e "s/^sha256sums=.*/sha256sums=('$sum')/" -e "s/^pkgrel=.*/pkgrel=$rel/" "$work/PKGBUILD"

# --nodeps: the build's needs are installed beforehand, and the run-time ones
# (nvtop, polkit) aren't needed to build. The package is a .pkg.tar.gz, which
# pacman installs like its default .zst.
build="cd '$work' && PKGEXT=.pkg.tar.gz makepkg --nodeps --noconfirm"
if [ "$(id -u)" = 0 ]; then
    id builder >/dev/null 2>&1 || useradd --create-home builder
    chown -R builder "$work"
    su builder -c "$build"
else
    sh -c "$build"
fi
cp "$work"/*.pkg.tar.gz "$work/PKGBUILD" "$out/"
ver=$(sed -n 's/^pkgver=//p' "$here/PKGBUILD")
[ -f "$out/qtmonitor-$ver-$rel-x86_64.pkg.tar.gz" ]
rm -rf "$work"
