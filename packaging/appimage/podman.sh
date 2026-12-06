#!/bin/sh
# The release workflow's AppImage jobs by hand, in podman containers: the
# build on Ubuntu 24.04, then the automated start on Ubuntu 24.04, Debian 13,
# Fedora 44 and Arch.
#
#   packaging/appimage/podman.sh OUTDIR [build | start | all]
#
# It builds the last commit (`git archive HEAD`), as a release would, or with
# QTMONITOR_SOURCE=worktree the files of the working tree that git tracks or
# would (uncommitted changes included, ignored files not). OUTDIR gets the
# AppImage and a log per step. Downloads and the build directory are kept
# between runs in podman volumes named qtmonitor-appimage-*: `podman volume
# rm` them for a build from nothing.
set -eu

usage="usage: packaging/appimage/podman.sh OUTDIR [build | start | all]"
top=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "${1:?$usage}"
out=$(cd "$1" && pwd)
what=${2:-all}
for tool in podman git tar; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "packaging/appimage/podman.sh: $tool not found on PATH" >&2
        exit 1
    }
done
version=$(sh "$top/packaging/version.sh" | sed 's/^version=//')
volume=qtmonitor-appimage

# The source as a release has it, in a volume of its own.
podman volume create --ignore "$volume-src" >/dev/null
if [ "${QTMONITOR_SOURCE-}" = worktree ]; then
    git -C "$top" ls-files -z -co --exclude-standard |
        (cd "$top" && xargs -0 tar -c --ignore-failed-read -f - --)
else
    git -C "$top" archive HEAD
fi | podman run --rm -i -v "$volume-src:/src" \
    docker.io/library/ubuntu:24.04 sh -c 'rm -rf /src/* /src/.[!.]* && tar -x -C /src'

case $what in
build | all)
    echo "building on ubuntu:24.04 (log: $out/build.log)"
    podman run --rm -v "$volume-src:/src:ro" -v "$volume-build:/cache" -v "$out:/out" \
        docker.io/library/ubuntu:24.04 sh -c "set -e
            sh /src/packaging/appimage/hosts.sh build
            sh /src/packaging/appimage/fetch.sh /cache/deps
            QTMONITOR_BUILD_DIR=/cache/build sh /src/packaging/appimage/build.sh $version /cache/deps /out" \
        >"$out/build.log" 2>&1 || {
        tail -n 30 "$out/build.log"
        echo "packaging/appimage/podman.sh: the build failed" >&2
        exit 1
    }
    ;;
start) ;;
*)
    echo "$usage" >&2
    exit 2
    ;;
esac
[ "$what" = build ] && exit 0

image=qtmonitor-$version-x86_64.AppImage
[ -f "$out/$image" ] || {
    echo "packaging/appimage/podman.sh: no $image in $out (build first)" >&2
    exit 1
}
failed=
for base in ubuntu:24.04 debian:13 fedora:44 archlinux:latest; do
    name=${base%%:*}
    echo "starting on $base (log: $out/start-$name.log)"
    if podman run --rm -v "$volume-src:/src:ro" -v "$out:/out:ro" \
        "docker.io/library/$base" sh -c "set -e
            sh /src/packaging/appimage/hosts.sh start
            sh /src/packaging/appimage/test.sh /out/$image $version" \
        >"$out/start-$name.log" 2>&1; then
        echo "  $base: the AppImage starts"
    else
        tail -n 30 "$out/start-$name.log"
        echo "  $base: FAILED"
        failed="$failed $base"
    fi
done
[ -z "$failed" ] || {
    echo "packaging/appimage/podman.sh: failed on$failed" >&2
    exit 1
}
