#!/bin/sh
# build-podium-video: build the ARM video decoder helper the packages stage as
# /data/podium/bin/podium-video.
#
# It links the Y2's own FFmpeg libraries: the headers and link libraries live
# in firmware/.cache/video/{include,player-libs,lib}, which stay out of git.
# make-flash-package.py refuses a package with a guest when
# firmware/.cache/video/podium-video is missing.
#
# The default build runs arm-linux-gnueabihf-gcc in the vpod-arm:latest image
# (the Y2 is hard-float ARMv7 with NEON). Set VPOD_ARM_IMAGE to use another
# image, or run with arm-linux-gnueabihf-gcc in PATH outside Docker.
#
# Usage: tools/build-podium-video.sh [OUT]
#   OUT  output path, default firmware/.cache/video/podium-video
set -eu

root=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
out=${1:-firmware/.cache/video/podium-video}
case "$out" in
    "$root"/*) out=${out#"$root"/} ;;
esac
in_container=${PODIUM_IN_CONTAINER:-}
export PODIUM_IN_CONTAINER

die() { echo "build-podium-video: $*" >&2; exit 1; }

if [ -z "$in_container" ] && ! command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    command -v docker >/dev/null 2>&1 || die "no arm-linux-gnueabihf-gcc and no docker"
    docker info >/dev/null 2>&1 || die "docker is installed but its daemon is not running"
    exec docker run --rm --network none -v "$root":/src -w /src \
        -e PODIUM_IN_CONTAINER=1 \
        "${VPOD_ARM_IMAGE:-vpod-arm:latest}" /src/tools/build-podium-video.sh "$out"
fi

cd "$root"
[ -d firmware/.cache/video/include ] || die "missing firmware/.cache/video/include (Y2 FFmpeg headers)"
[ -d firmware/.cache/video/player-libs ] || die "missing firmware/.cache/video/player-libs (Y2 FFmpeg libraries)"
[ -d firmware/.cache/video/lib ] || die "missing firmware/.cache/video/lib (Y2 FFmpeg libraries)"
mkdir -p "$(dirname "$out")"

echo "build-podium-video: $out"
arm-linux-gnueabihf-gcc -O2 -Wall -Wextra -mcpu=cortex-a7 -mfpu=neon-vfpv4 \
    -Ifirmware/.cache/video/include firmware/poc/podium-video.c -o "$out" \
    -Lfirmware/.cache/video/player-libs -Lfirmware/.cache/video/lib \
    -Wl,--allow-shlib-undefined -lavformat -lavcodec -lswscale -lavutil ||
    die "podium-video.c failed to build"
echo "build-podium-video: done"
