#!/usr/bin/env bash
# build-y1-nugget.sh — Build & package vPod (RepriseOS, iPod Classic 2.0.5, Rockbox)
# for Innioasis Y1 on Nugget OS (Nugget Linux 6.18.56 + InniLib 2.0).
#
# Usage:
#   INNILIB_DIR=/path/to/!nugget/main/innilib ./tools/build-y1-nugget.sh
#   ROCKBOX_GUEST_BIN=/path/to/ipod6g/rockbox.bin ./tools/build-y1-nugget.sh
set -Eeuo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
CROSS="${CROSS:-arm-linux-gnueabihf-}"
CC="${CROSS}gcc"
STRIP="${CROSS}strip"

# Default to sibling !nugget/main/innilib if present
INNILIB_DIR="${INNILIB_DIR:-$ROOT/../!nugget/main/innilib}"
OUT_DIR="${OUT_DIR:-$ROOT/firmware/out/y1_nugget}"
STAGE_ROOT="$OUT_DIR/stage"
STAGE_DIR="$STAGE_ROOT/.vpod"

# shellcheck source=../firmware/devices/y1_nugget/build.env
source "$ROOT/firmware/devices/y1_nugget/build.env"

WARN="-Wall -Wextra -Wno-unused-parameter"
INC="-I$ROOT/firmware/runner -I$ROOT/firmware/devices"

die() { echo "build-y1-nugget: $*" >&2; exit 1; }

command -v "$CC" >/dev/null 2>&1 || die "cross-compiler $CC not found"
[[ -f "$INNILIB_DIR/include/innilib.h" ]] || die "InniLib 2.0 headers not found at $INNILIB_DIR/include/innilib.h"

rm -rf "$STAGE_ROOT"
mkdir -p "$STAGE_DIR/bin" "$STAGE_DIR/guest/classic" "$STAGE_DIR/rb" "$OUT_DIR"

echo "[1/6] Building InniLib 2.0 static library (build/libinni.a)..."
make -C "$INNILIB_DIR" DEVICE=y1 CROSS_COMPILE="$CROSS" build/libinni.a

echo "[2/6] Building $DEV_RUNNER_BIN (PP502x + S5L8702, Y1 Nugget 6.18)..."
(cd "$ROOT/firmware/runner" &&
    "$CC" $DEV_ARCH_CFLAGS -std=gnu99 $WARN -static -I. -I"$ROOT/firmware/devices" \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c \
        disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c \
        image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c \
        pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c \
        usb_role.c vcpu.c vdisk.c video.c vpu.c \
        "$ROOT"/firmware/runner/faad/*.o \
        -lpthread -lm -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code \
        -o "$STAGE_DIR/bin/$DEV_RUNNER_BIN")
"$STRIP" "$STAGE_DIR/bin/$DEV_RUNNER_BIN"

echo "[3/6] Building inni-pcm-sink (InniLib 2.0 audio/BT/FM/CPU/power helper)..."
FDK_LIB=""
if [[ -f "$INNILIB_DIR/third_party/fdk-aac/lib/libfdk-aac.a" ]]; then
    FDK_LIB="$INNILIB_DIR/third_party/fdk-aac/lib/libfdk-aac.a"
fi
"$CC" $DEV_ARCH_CFLAGS -std=gnu99 $WARN \
    -I"$INNILIB_DIR/include" \
    "$ROOT/firmware/devices/y1_nugget/inni-pcm-sink.c" \
    "$INNILIB_DIR/build/libinni.a" $FDK_LIB -lpthread -lm \
    -o "$STAGE_DIR/bin/inni-pcm-sink"
"$STRIP" "$STAGE_DIR/bin/inni-pcm-sink"

echo "[4/6] Building Y1 front-end & guest helper binaries..."
"$CC" $DEV_ARCH_CFLAGS -std=gnu99 $WARN -static \
    "$ROOT/firmware/devices/y1_nugget/podium-radio-ctl.c" \
    -o "$STAGE_DIR/bin/podium-radio-ctl"
"$STRIP" "$STAGE_DIR/bin/podium-radio-ctl"
for bin in podium-conduit podium-library podium-radio podium-flagdisk \
           reprise-assemble iridium-rbroot iridium-screenshot; do
    "$CC" $DEV_ARCH_CFLAGS -std=gnu99 $WARN -static $INC \
        "$ROOT/firmware/poc/${bin}.c" -lpthread -lm \
        -o "$STAGE_DIR/bin/${bin}"
    "$STRIP" "$STAGE_DIR/bin/${bin}"
done
"$CC" $DEV_ARCH_CFLAGS -std=gnu99 $WARN -static $INC \
    "$ROOT/firmware/poc/podium-emulator.c" \
    "$ROOT/firmware/poc/iridium-gpu.c" \
    "$ROOT/firmware/poc/snapshot_guard.c" \
    "$ROOT/firmware/poc/keep_awake.c" \
    -lpthread -lm -o "$STAGE_DIR/bin/podium-emulator"
"$STRIP" "$STAGE_DIR/bin/podium-emulator"

echo "[5/6] Staging iPod Classic 2.0.5, RepriseOS, extensions, and Rockbox guest..."
GUEST_SRC="$ROOT/firmware/guest/classic-2.0.5"
if [[ -d "$GUEST_SRC" ]]; then
    cp -a "$GUEST_SRC"/. "$STAGE_DIR/guest/classic/"
    if [[ -f "$GUEST_SRC/osos.bin" ]]; then
        cp -f "$GUEST_SRC/osos.bin" "$STAGE_DIR/guest/osos.bin"
        cp -f "$GUEST_SRC/osos.bin" "$STAGE_DIR/guest/classic/osos-2.0.5.body"
    fi
fi
if [[ -n "${ROCKBOX_GUEST_BIN:-}" && -f "$ROCKBOX_GUEST_BIN" ]]; then
    cp -f "$ROCKBOX_GUEST_BIN" "$STAGE_DIR/rb/rockbox.bin"
    echo "      Staged Rockbox guest binary from $ROCKBOX_GUEST_BIN"
else
    echo "      Note: set ROCKBOX_GUEST_BIN=/path/to/rockbox.bin to bundle Rockbox guest (or copy to /mnt/sdcard/.vpod/rb/rockbox.bin)"
fi

echo "[6/6] Packaging Nugget OS app ($OUT_DIR/vpod_y1_nugget.zip)..."
install -m 0755 "$ROOT/firmware/devices/y1_nugget/vpod" "$STAGE_DIR/vpod"
install -m 0644 "$ROOT/firmware/devices/y1_nugget/APP_MANIFEST.NUG" "$STAGE_DIR/APP_MANIFEST.NUG"
install -m 0644 "$ROOT/firmware/devices/y1_nugget/APP_ICN.PNG" "$STAGE_DIR/APP_ICN.PNG"

rm -f "$OUT_DIR/vpod_y1_nugget.zip"
(cd "$STAGE_ROOT" && zip -qr "$OUT_DIR/vpod_y1_nugget.zip" .vpod)
echo "Done: $OUT_DIR/vpod_y1_nugget.zip"
