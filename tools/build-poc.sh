#!/bin/sh
# build-poc: build the ARM programs a flashable package installs.
#
# Outputs for the Y2's Cortex-A7. The runner and platform tools are static;
# the guest front end, wireless sender and OAuth helper link the device's own
# libraries:
#   firmware/.cache/poc/runner-y2     the guest runtime
#   firmware/poc/podium-conduit       the boot selector / front-end supervisor
#   firmware/poc/podium-emulator      the guest front end
#   firmware/poc/podium-library       the library builder
#   firmware/poc/iridium-youtube      the YouTube Music screen
#   firmware/poc/iridium-youtube-ctl  its search, playlist and download helper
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
    dpkg --add-architecture armhf >/dev/null 2>&1 || true
    apt-get -o Acquire::Retries=10 update -qq >/dev/null 2>&1 ||
        die "apt-get update failed"
    DEBIAN_FRONTEND=noninteractive apt-get -o Acquire::Retries=10 install -y -qq \
        gcc-arm-linux-gnueabihf libc6-dev-armhf-cross \
        libdrm-dev:armhf libgbm-dev:armhf libegl-dev:armhf libgles-dev:armhf libssl-dev:armhf >/dev/null 2>&1 ||
        die "cannot install the armhf cross compiler and dev headers"
    cross=arm-linux-gnueabihf-
fi

CC="${cross}gcc"
STRIP="${cross}strip"
ARCH="-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm -D_FILE_OFFSET_BITS=64"
WARN="-Wall -Wextra"
# A target sysroot with EGL/GBM/DRM and OpenSSL is needed to rebuild the
# dynamic front end, wireless sender and OAuth helper. Point SYSROOT at a
# Y2 rootfs extract; without one, existing build artifacts are left untouched.
SYSROOT=${SYSROOT:-"$root/firmware/.cache/sysroot"}

# Build one static program. Inputs: source, output, extra flags.
build() {
    src=$1; out=$2; shift 2
    echo "build-poc: $out"
    mkdir -p "$(dirname "$out")"
    "$CC" $ARCH -std=gnu99 $WARN -static -I"$root/firmware/runner" -o "$out" "$src" "$@" ||
        die "$src failed to build"
    "$STRIP" "$out"
}

# Build one shared-library-linked program against target Y2 sysroot libs.
build_dyn() {
    src=$1; out=$2; shift 2
    echo "build-poc (dyn): $out"
    mkdir -p "$(dirname "$out")"
    "$CC" $ARCH -std=gnu99 $WARN -I"$root/firmware/runner" -idirafter /usr/include -I/usr/include/arm-linux-gnueabihf -I/usr/include/libdrm \
        "$src" "$@" -o "$out" || die "$src failed to build"
    "$STRIP" "$out"
}

# The runner is built from its shared modules plus both PP502x and S5L8702
# machine backends.
echo "build-poc: firmware/.cache/poc/runner-y2"
mkdir -p "$root/firmware/.cache/poc"
(cd "$root/firmware/runner" &&
    "$CC" $ARCH -std=gnu99 $WARN -static -I. \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c \
        disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c \
        image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c \
        pv.c rb_root.c s5l8702.c alac.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c vpu.c \
        "$root"/firmware/runner/faad/*.o \
        -lpthread -lm -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code \
        -o "$root/firmware/.cache/poc/runner-y2") || die "the runner failed to build"
"$STRIP" "$root/firmware/.cache/poc/runner-y2"

# Core static tools
build "$root/firmware/poc/podium-conduit.c" "$root/firmware/poc/podium-conduit" -lm -lpthread
build "$root/firmware/poc/podium-reborn.c" "$root/firmware/poc/podium-reborn" -lm -lpthread
build "$root/firmware/poc/podium-library.c" "$root/firmware/poc/podium-library" -lm
build "$root/firmware/poc/podium-msc.c" "$root/firmware/poc/podium-msc" -lpthread
build "$root/firmware/poc/podium-radio.c" "$root/firmware/poc/podium-radio" -lm -lpthread
build "$root/firmware/poc/podium-iap.c" "$root/firmware/poc/podium-iap"
build "$root/firmware/poc/podium-flagdisk.c" "$root/firmware/poc/podium-flagdisk"

# Iridium platform utilities
build "$root/firmware/poc/iridium-pointer.c" "$root/firmware/poc/iridium-pointer" -lm -lpthread
build "$root/firmware/poc/iridium-voice.c" "$root/firmware/poc/iridium-voice" -lm -lpthread
build "$root/firmware/poc/iridium-rbroot.c" "$root/firmware/poc/iridium-rbroot"
build "$root/firmware/poc/iridium-splash.c" "$root/firmware/poc/iridium-splash" -lm
echo "build-poc: $root/firmware/poc/iridium-splash-full"
"$CC" $ARCH -std=gnu99 $WARN -static -I"$root/firmware/runner" -DIR_BOOT_APPLE=0 \
    -o "$root/firmware/poc/iridium-splash-full" "$root/firmware/poc/iridium-splash.c" -lm ||
    die "iridium-splash-full failed to build"
"$STRIP" "$root/firmware/poc/iridium-splash-full"
build "$root/firmware/poc/iridium-offline-charge.c" "$root/firmware/poc/iridium-offline-charge" -lm
build "$root/firmware/poc/iridium-lowpower.c" "$root/firmware/poc/iridium-lowpower" -lm
build "$root/firmware/poc/iridium-testkeys.c" "$root/firmware/poc/iridium-testkeys"
build "$root/firmware/poc/iridium-ipsw.c" "$root/firmware/poc/iridium-ipsw"
build "$root/firmware/poc/iridium-fatmove.c" "$root/firmware/poc/iridium-fatmove"
build "$root/firmware/poc/iridium-fatlabel.c" "$root/firmware/poc/iridium-fatlabel"
build "$root/firmware/poc/reprise-assemble.c" "$root/firmware/poc/reprise-assemble"
build "$root/firmware/poc/iridium-panel.c" "$root/firmware/poc/iridium-panel" -lm
build "$root/firmware/poc/iridium-screenshot.c" "$root/firmware/poc/iridium-screenshot"
build "$root/firmware/poc/iridium-ctld.c" "$root/firmware/poc/iridium-ctld"
build "$root/firmware/poc/iridium-uevent-wait.c" "$root/firmware/poc/iridium-uevent-wait"
# The VNC bridge the Iridium menus switch on for remote viewing.
build "$root/firmware/poc/iridium-vncd.c" "$root/firmware/poc/iridium-vncd"
build "$root/firmware/poc/iridium-y2-settings.c" \
    "$root/firmware/poc/desktop-overlay/usr/bin/iridium-y2-settings"

# YouTube Music: the 480x360 screen and the helper that performs OAuth,
# search, playlists and downloads. install-vpod.py ships both, so they are
# part of the normal build rather than a hand-built extra: a package without
# them leaves the Tools > YouTube Music row with only the old radio fallback.
build "$root/firmware/poc/iridium-youtube.c" "$root/firmware/poc/iridium-youtube" -lm
build "$root/firmware/poc/iridium-youtube-ctl.c" "$root/firmware/poc/iridium-youtube-ctl"

# ALSA PCM tap shared library for wireless audio
echo "build-poc: $root/firmware/poc/podium-wireless-tap.so"
"$CC" $ARCH -std=gnu99 $WARN -shared -fPIC \
    -o "$root/firmware/poc/podium-wireless-tap.so" \
    "$root/firmware/poc/podium-wireless-tap.c" -ldl || die "podium-wireless-tap.c failed to build"
"$STRIP" "$root/firmware/poc/podium-wireless-tap.so"

# The YouTube OAuth helper links the device's OpenSSL 4. The toolchain does
# not carry those libraries, so use the sysroot when it has them, otherwise
# the local target-library cache. Host OpenSSL headers are compatible, but
# target libc headers must stay first: -idirafter keeps a host stdlib.h from
# being chosen for the ARM target.
if [ -n "${YTAUTH_LIBS:-}" ]; then
    : # explicit override
elif [ -d "$SYSROOT/usr/lib" ]; then
    YTAUTH_LIBS="$SYSROOT/usr/lib"
else
    YTAUTH_LIBS=/tmp/y2-sysroot-libs
fi
if [ -f "$YTAUTH_LIBS/libssl.so" ] && [ -f "$YTAUTH_LIBS/libcrypto.so" ]; then
    echo "build-poc: $root/firmware/poc/podium-ytauth"
    "$CC" $ARCH -std=gnu99 $WARN -Wno-deprecated-declarations \
        -I"$root/firmware/runner" -idirafter /usr/include \
        "$root/firmware/poc/podium-ytauth.c" \
        -L"$YTAUTH_LIBS" -Wl,-rpath,/usr/lib -Wl,--allow-shlib-undefined \
        -lssl -lcrypto -o "$root/firmware/poc/podium-ytauth" ||
        die "podium-ytauth.c failed to build"
    "$STRIP" "$root/firmware/poc/podium-ytauth"
else
    echo "build-poc: warning: no target OpenSSL at $YTAUTH_LIBS; podium-ytauth not rebuilt" >&2
fi

# Target-sysroot dynamically linked programs (EGL/GBM/DRM & TLS)
if [ -d "$SYSROOT/usr/lib" ]; then
    build_dyn "$root/firmware/poc/podium-emulator.c" "$root/firmware/poc/podium-emulator" \
        "$root/firmware/poc/iridium-gpu.c" "$root/firmware/poc/snapshot_guard.c" \
        "$root/firmware/poc/keep_awake.c" \
        -L"$SYSROOT/usr/lib" -Wl,-rpath-link,"$SYSROOT/usr/lib:$SYSROOT/lib" \
        -Wl,--allow-shlib-undefined -lgbm -ldrm -lEGL -lGLESv2 -lm -lpthread
    build_dyn "$root/firmware/poc/podium-wireless.c" "$root/firmware/poc/podium-wireless" \
        -L"$SYSROOT/usr/lib" -Wl,-rpath-link,"$SYSROOT/usr/lib:$SYSROOT/lib" \
        -Wl,--allow-shlib-undefined -lssl -lcrypto -lm -lpthread
else
    echo "build-poc: warning: no sysroot at $SYSROOT; existing podium-emulator and podium-wireless left untouched" >&2
fi

# The wheel-direction check drives the real pad path from a file and checks
# the boot splash. They are test helpers, not shipped programs, but the same
# cross compiler builds them.
build "$root/firmware/poc/tests/fbready.c" "$root/firmware/.cache/poc/fbready"
echo "build-poc: firmware/.cache/poc/wheel-shim.so"
"$CC" $ARCH -U_FILE_OFFSET_BITS -shared -fPIC -O2 -o "$root/firmware/.cache/poc/wheel-shim.so" \
    "$root/firmware/poc/tests/wheel-shim.c" -ldl || die "the wheel shim failed to build"

echo "build-poc: done"
