#!/bin/sh
# Build the macOS vPod host runner, its Classic firmware disk, and the native
# iPod Classic front end. Run from anywhere; outputs go to platform/macos/.build.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
out="$here/.build"
mkdir -p "$out"

export PATH="/opt/homebrew/sbin:/opt/homebrew/bin:$PATH"

echo "vpod-macos: building the production Classic runner for this host"
bridge=usb_bridge.c
case $(uname -s) in Linux) ;; *) bridge=usb_bridge_stub.c ;; esac
(cd "$root/firmware/runner" &&
    ${CC:-cc} -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
        dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
        hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c \
        privtrap.c pv.c rb_root.c s5l8702.c uartc.c "$bridge" usb_bridge_dwc2.c usb_classic.c usb_role.c \
        vcpu.c vdisk.c video.c \
        -lpthread -lm -o "$out/runner-host")

if [ ! -f "$out/disk.img" ]; then
    echo "vpod-macos: building the Classic firmware disk"
    python3 "$root/tools/make-firmware-disk.py" "$out/disk.img" --minimal-data \
        --rvx "$root/firmware/guest/classic-2.0.5/extensions" >"$out/disk.log" 2>&1 ||
        { cat "$out/disk.log"; echo "vpod-macos: firmware disk build failed" >&2; exit 1; }
fi

echo "vpod-macos: building the Swift front end"
swiftc -O -swift-version 5 \
    -framework Cocoa -framework CoreGraphics -framework ImageIO \
    "$here/Sources/VpodMac/main.swift" -o "$out/vpod-mac"

echo "vpod-macos: built $out/vpod-mac"
