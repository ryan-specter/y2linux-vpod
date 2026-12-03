#!/bin/sh
# build-poc: build the ARM programs a flashable package installs.
#
# Outputs (all for the Y2's Cortex-A7, statically linked):
#   firmware/.cache/poc/runner-y2     the guest runtime
#   firmware/poc/podium-conduit       the boot selector / front-end supervisor
#   firmware/poc/podium-emulator      the guest front end
#   firmware/poc/podium-library       the library builder
#
# The outputs are build artifacts: .gitignore keeps them out of the tree, and
# install-vpod.py / make-flash-package.py refuse to build a package without
# them. Run this first on a fresh clone.
#
# Toolchain: $CROSS (default arm-none-linux-gnueabihf-). The Y2 needs the
# hard-float ABI and VFP, so the flags name the FPU explicitly; a toolchain
# that defaults to soft float would otherwise produce a binary the player
# cannot load.
#
# Without a cross compiler but with Docker, the script runs itself in a
# Debian container, which installs its own armhf cross compiler. Set
# PODIUM_NO_DOCKER=1 to make that an error instead.
#
# Usage: tools/build-poc.sh
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
cross=${CROSS:-arm-none-linux-gnueabihf-}
PODIUM_IN_CONTAINER=${PODIUM_IN_CONTAINER:-}
export PODIUM_IN_CONTAINER

# Say what is missing and stop.
die() { echo "build-poc: $*" >&2; exit 1; }

if [ -z "$PODIUM_IN_CONTAINER" ] && ! command -v "${cross}gcc" >/dev/null 2>&1; then
    [ -z "${PODIUM_NO_DOCKER:-}" ] || die "no ${cross}gcc and PODIUM_NO_DOCKER is set"
    command -v docker >/dev/null 2>&1 || die "no ${cross}gcc and no docker"
    docker info >/dev/null 2>&1 || die "docker is installed but its daemon is not running"
    echo "build-poc: no ${cross}gcc; building in a Debian container"
    exec docker run --rm --network host -v "$root":/src -w /src \
        -e PODIUM_IN_CONTAINER=1 debian:bookworm /src/tools/build-poc.sh
fi

if [ -n "$PODIUM_IN_CONTAINER" ]; then
    # The container is disposable: its compiler and armhf sysroot come from
    # Debian, and the ABI flags below make its output match the Y2.
    apt-get -o Acquire::Retries=10 update -qq >/dev/null 2>&1 ||
        die "apt-get update failed"
    DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq \
        gcc-arm-linux-gnueabihf libc6-dev-armhf-cross >/dev/null 2>&1 ||
        die "cannot install the armhf cross compiler"
    cross=arm-linux-gnueabihf-
fi

CC="${cross}gcc"
STRIP="${cross}strip"
ARCH="-O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm"
WARN="-Wall -Wextra"

# Build one program. Inputs: source, output, extra flags. Static linking is
# what the player runs: the image has no shared C library for these.
build() {
    src=$1; out=$2; shift 2
    echo "build-poc: $out"
    mkdir -p "$(dirname "$out")"
    $CC $ARCH -std=gnu99 $WARN -static -I"$root/firmware/runner" "$@" -o "$out" "$src" ||
        die "$src failed to build"
    $STRIP "$out"
}

# The runner is one program made of every .c beside it.
echo "build-poc: firmware/.cache/poc/runner-y2"
mkdir -p "$root/firmware/.cache/poc"
(cd "$root/firmware/runner" &&
    $CC $ARCH -std=gnu99 $WARN -static -I. \
        *.c -lpthread -Wl,-Ttext-segment=0x20000000 -Wl,-z,noseparate-code \
        -o "$root/firmware/.cache/poc/runner-y2") || die "the runner failed to build"
$STRIP "$root/firmware/.cache/poc/runner-y2"

build "$root/firmware/poc/podium-conduit.c" "$root/firmware/poc/podium-conduit" -lm -lpthread
build "$root/firmware/poc/podium-emulator.c" "$root/firmware/poc/podium-emulator" -lm -lpthread
build "$root/firmware/poc/podium-library.c" "$root/firmware/poc/podium-library" -lm
build "$root/firmware/poc/podium-radio.c" "$root/firmware/poc/podium-radio" -lm -lpthread

echo "build-poc: done"
