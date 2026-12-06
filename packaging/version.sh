#!/bin/sh
# The release's version: CMakeLists.txt's project(), which every other place
# that names it must repeat. With a tag, also checks that the tag names it,
# with or without a leading "v".
#
#   packaging/version.sh [TAG]    prints version=X.Y.Z, or says what differs
set -eu

top=$(cd "$(dirname "$0")/.." && pwd)
fail() {
    echo "packaging/version.sh: $*" >&2
    exit 1
}

# project(qtmonitor spans several lines; its VERSION is the first after it.
v=$(awk '/^project\(qtmonitor/ { on = 1 } on && $1 == "VERSION" { print $2; exit }' \
    "$top/CMakeLists.txt")
[ -n "$v" ] || fail "no VERSION in CMakeLists.txt's project()"
grep -q "^pkgver=$v\$" "$top/packaging/arch/PKGBUILD" ||
    fail "packaging/arch/PKGBUILD's pkgver isn't $v"
# The newest release in the AppStream metadata comes first.
first=$(sed -n 's/^ *<release version="\([^"]*\)".*/\1/p' "$top/org.qtmonitor.app.metainfo.xml" |
    head -n 1)
[ "$first" = "$v" ] || fail "org.qtmonitor.app.metainfo.xml's newest release is '$first', not $v"
grep -Eq "^## $v( |\$)" "$top/CHANGELOG.md" ||
    fail "CHANGELOG.md has no section for $v"
if [ $# -gt 0 ] && [ "${1#v}" != "$v" ]; then
    fail "tag $1 doesn't name version $v"
fi
echo "version=$v"
