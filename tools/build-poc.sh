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
# Usage: tools/build-poc.sh [--device <id>] [--list-devices]
set -eu

root=$(cd "$(dirname "$0")/.." && pwd)
DEVICE=${IRIDIUM_DEVICE:-y2}
while [ $# -gt 0 ]; do
    case "$1" in
        --device|-d)
            [ $# -ge 2 ] || { echo "build-poc: --device requires an argument" >&2; exit 1; }
            DEVICE=$2
            shift 2
            ;;
        --device=*)
            DEVICE=${1#--device=}
            shift
            ;;
        --list-devices)
            for d in "$root"/firmware/devices/*/device.h; do
                [ -f "$d" ] || continue
                basename "$(dirname "$d")"
            done
            exit 0
            ;;
        *)
            echo "build-poc: unknown option '$1' (try --device <id> or --list-devices)" >&2
            exit 1
            ;;
    esac
done

DEV_DIR="$root/firmware/devices/$DEVICE"
[ -f "$DEV_DIR/device.h" ] || { echo "build-poc: unknown device '$DEVICE' (missing $DEV_DIR/device.h)" >&2; exit 1; }
DEV_ID="$DEVICE"
DEV_NAME="$DEVICE"
DEV_ARCH_CFLAGS="-O3 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm -D_FILE_OFFSET_BITS=64"
DEV_RUNNER_BIN="runner-$DEVICE"
DEV_HAS_GPU_DRM=1
DEV_BUILD_Y2_EXTRAS=1
if [ -f "$DEV_DIR/build.env" ]; then
    # shellcheck disable=SC1090
    . "$DEV_DIR/build.env"
fi

if [ -n "${CROSS:-}" ]; then
    cross=$CROSS
elif command -v arm-none-linux-gnueabihf-gcc >/dev/null 2>&1; then
    cross=arm-none-linux-gnueabihf-
elif command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    cross=arm-linux-gnueabihf-
else
    cross=arm-none-linux-gnueabihf-
fi
PODIUM_IN_CONTAINER=${PODIUM_IN_CONTAINER:-}
export PODIUM_IN_CONTAINER
export IRIDIUM_DEVICE="$DEVICE"

# Say what is missing and stop.
die() { echo "build-poc: $*" >&2; exit 1; }

if [ -z "$PODIUM_IN_CONTAINER" ] && ! command -v "${cross}gcc" >/dev/null 2>&1; then
    [ -z "${PODIUM_NO_DOCKER:-}" ] || die "no ${cross}gcc and PODIUM_NO_DOCKER is set"
    command -v docker >/dev/null 2>&1 || die "no ${cross}gcc and no docker"
    docker info >/dev/null 2>&1 || die "docker is installed but its daemon is not running"
    echo "build-poc: no ${cross}gcc; building in a Debian container"
    exec docker run --rm --network host -v "$root":/src -w /src \
        -e PODIUM_IN_CONTAINER=1 -e IRIDIUM_DEVICE="$DEVICE" debian:bookworm /src/tools/build-poc.sh --device "$DEVICE"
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
DEV_CFLAGS="-I$root/firmware/devices -DIRIDIUM_DEVICE_HEADER=\"${DEVICE}/device.h\""
ARCH="$DEV_ARCH_CFLAGS $DEV_CFLAGS"
WARN="-Wall -Wextra"
# Output roots: keep legacy paths for y2; isolate other devices under firmware/.cache/poc/<device>
if [ "$DEVICE" = "y2" ]; then
    OUT_POC="$root/firmware/poc"
    OUT_CACHE="$root/firmware/.cache/poc"
else
    OUT_POC="$root/firmware/.cache/poc/$DEVICE"
    OUT_CACHE="$root/firmware/.cache/poc/$DEVICE"
fi
echo "build-poc: target device=$DEV_ID ($DEV_NAME), gpu_drm=$DEV_HAS_GPU_DRM"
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
echo "build-poc: $OUT_CACHE/$DEV_RUNNER_BIN"
mkdir -p "$OUT_CACHE" "$OUT_POC"
(cd "$root/firmware/runner" &&
    "$CC" $ARCH -std=gnu99 $WARN -static -I. \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c \
        disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c \
        image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c \
        pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c \
        "$root"/firmware/runner/faad/*.o \
        -lpthread -lm -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code \
        -o "$OUT_CACHE/$DEV_RUNNER_BIN") || die "the runner failed to build"
"$STRIP" "$OUT_CACHE/$DEV_RUNNER_BIN"

# Core static tools
build "$root/firmware/poc/podium-conduit.c" "$OUT_POC/podium-conduit" -lm -lpthread
build "$root/firmware/poc/podium-library.c" "$OUT_POC/podium-library" -lm
build "$root/firmware/poc/podium-flagdisk.c" "$OUT_POC/podium-flagdisk"

if [ "$DEV_BUILD_Y2_EXTRAS" -eq 1 ]; then
    build "$root/firmware/poc/podium-reborn.c" "$OUT_POC/podium-reborn" -lm -lpthread
    build "$root/firmware/poc/podium-msc.c" "$OUT_POC/podium-msc" -lpthread
    build "$root/firmware/poc/podium-radio.c" "$OUT_POC/podium-radio" -lm -lpthread
    build "$root/firmware/poc/podium-iap.c" "$OUT_POC/podium-iap"

    # Iridium platform utilities
    build "$root/firmware/poc/iridium-pointer.c" "$OUT_POC/iridium-pointer" -lm -lpthread
    build "$root/firmware/poc/iridium-voice.c" "$OUT_POC/iridium-voice" -lm -lpthread
    build "$root/firmware/poc/iridium-rbroot.c" "$OUT_POC/iridium-rbroot"
    build "$root/firmware/poc/iridium-splash.c" "$OUT_POC/iridium-splash" -lm
    build "$root/firmware/poc/iridium-testkeys.c" "$OUT_POC/iridium-testkeys"
    build "$root/firmware/poc/iridium-ipsw.c" "$OUT_POC/iridium-ipsw"
    build "$root/firmware/poc/iridium-fatmove.c" "$OUT_POC/iridium-fatmove"
    build "$root/firmware/poc/iridium-fatlabel.c" "$OUT_POC/iridium-fatlabel"
    build "$root/firmware/poc/reprise-assemble.c" "$OUT_POC/reprise-assemble"
    build "$root/firmware/poc/iridium-panel.c" "$OUT_POC/iridium-panel" -lm
    build "$root/firmware/poc/iridium-screenshot.c" "$OUT_POC/iridium-screenshot"
    build "$root/firmware/poc/iridium-ctld.c" "$OUT_POC/iridium-ctld"
    # The VNC bridge the Iridium menus switch on for remote viewing.
    build "$root/firmware/poc/iridium-vncd.c" "$OUT_POC/iridium-vncd"
    build "$root/firmware/poc/iridium-y2-settings.c" \
        "$root/firmware/poc/desktop-overlay/usr/bin/iridium-y2-settings"

    # YouTube Music: the 480x360 screen and the helper that performs OAuth,
    # search, playlists and downloads.
    build "$root/firmware/poc/iridium-youtube.c" "$OUT_POC/iridium-youtube" -lm
    build "$root/firmware/poc/iridium-youtube-ctl.c" "$OUT_POC/iridium-youtube-ctl"

    # ALSA PCM tap shared library for wireless audio
    echo "build-poc: $OUT_POC/podium-wireless-tap.so"
    "$CC" $ARCH -std=gnu99 $WARN -shared -fPIC \
        -o "$OUT_POC/podium-wireless-tap.so" \
        "$root/firmware/poc/podium-wireless-tap.c" -ldl || die "podium-wireless-tap.c failed to build"
    "$STRIP" "$OUT_POC/podium-wireless-tap.so"
else
    build "$root/firmware/poc/reprise-assemble.c" "$OUT_POC/reprise-assemble"
    build "$root/firmware/poc/iridium-ipsw.c" "$OUT_POC/iridium-ipsw"
    build "$root/firmware/poc/iridium-fatmove.c" "$OUT_POC/iridium-fatmove"
    build "$root/firmware/poc/iridium-fatlabel.c" "$OUT_POC/iridium-fatlabel"
    build "$root/firmware/poc/iridium-screenshot.c" "$OUT_POC/iridium-screenshot"
fi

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

# Guest front end: static CPU-scaler build when DEV_HAS_GPU_DRM=0 (e.g. nugget_y1),
# or dynamic DRM/GBM/EGL/GLESv2 build against target sysroot when DEV_HAS_GPU_DRM=1.
if [ "$DEV_HAS_GPU_DRM" -eq 0 ]; then
    build "$root/firmware/poc/podium-emulator.c" "$OUT_POC/podium-emulator" \
        "$root/firmware/poc/iridium-gpu.c" "$root/firmware/poc/snapshot_guard.c" \
        "$root/firmware/poc/keep_awake.c" -lm -lpthread
elif [ -d "$SYSROOT/usr/lib" ]; then
    build_dyn "$root/firmware/poc/podium-emulator.c" "$OUT_POC/podium-emulator" \
        "$root/firmware/poc/iridium-gpu.c" "$root/firmware/poc/snapshot_guard.c" \
        "$root/firmware/poc/keep_awake.c" \
        -L"$SYSROOT/usr/lib" -Wl,-rpath-link,"$SYSROOT/usr/lib:$SYSROOT/lib" \
        -Wl,--allow-shlib-undefined -lgbm -ldrm -lEGL -lGLESv2 -lm -lpthread
    build_dyn "$root/firmware/poc/podium-wireless.c" "$OUT_POC/podium-wireless" \
        -L"$SYSROOT/usr/lib" -Wl,-rpath-link,"$SYSROOT/usr/lib:$SYSROOT/lib" \
        -Wl,--allow-shlib-undefined -lssl -lcrypto -lm -lpthread
else
    echo "build-poc: warning: no sysroot at $SYSROOT; existing podium-emulator and podium-wireless left untouched" >&2
fi

# The wheel-direction check drives the real pad path from a file and checks
# the boot splash. They are test helpers, not shipped programs, but the same
# cross compiler builds them.
build "$root/firmware/poc/tests/fbready.c" "$root/firmware/.cache/poc/fbready"
echo "build-poc: $OUT_CACHE/wheel-shim.so"
"$CC" $ARCH -U_TIME_BITS -U_FILE_OFFSET_BITS -shared -fPIC -O2 -o "$OUT_CACHE/wheel-shim.so" \
    "$root/firmware/poc/tests/wheel-shim.c" -ldl || die "the wheel shim failed to build"

echo "build-poc: done"
