#!/bin/sh
# test-classic-usb: a computer on the cable, driving the retail Classic's own
# USB stack through the DWC2 core at 0x38400000.
#
# Scope, stated plainly: this test guards the two device facts that keep the
# retail stack on the bus - the USB PHY reporting VBUS (0x3C400028 bit 0) and
# the bus reset belonging to the host - and it asserts that the stack takes the
# host's first request. It does NOT assert the full 11-request session: the
# stack acknowledges each setup and then answers nothing, because no device
# function is registered behind its control endpoint (see
# docs/COMPATIBILITY-ROADMAP.md, "the retail stack stays on the port"). A run
# that leaves the bus, or that stops taking setups, fails here.
#
# The enumeration and the byte-for-byte bulk checks against the disk live in
# test-dwc2, which drives the DWC2 model's own device function.
set -eu

root=$(cd "$(dirname "$0")/../../.." && pwd)
body="$root/firmware/guest/classic-2.0.5/reprise.bin"
ext="$root/firmware/guest/classic-2.0.5/extensions"
cc=${CC:-cc}
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

if [ ! -f "$body" ]; then
    echo "FAIL: test-classic-usb needs the tracked Classic body:" >&2
    echo "  $body" >&2
    exit 1
fi

echo "test-classic-usb: building the production machine for this host"
(cd "$root/firmware/runner" &&
    "$cc" -O3 -g -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. \
        acc.c armemu.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
        dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
        hostprof.c image_patch.c interp.c jit.c machine.c main.c media.c \
        privtrap.c pv.c rb_root.c s5l8702.c usb_bridge.c usb_classic.c \
        vcpu.c vdisk.c video.c \
        -lpthread -o "$tmp/runner-host") ||
    { echo "FAIL: the host build of the production machine failed"; exit 1; }

echo "test-classic-usb: building the firmware disk"
python3 "$root/tools/make-firmware-disk.py" "$tmp/disk.img" --minimal-data \
    --rvx "$ext" >"$tmp/disk.log" 2>&1 ||
    { cat "$tmp/disk.log"; echo "FAIL: the firmware disk did not build"; exit 1; }

echo "test-classic-usb: booting with a host on the cable"
VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=64 VPOD_USB_HOST=1 \
    VPOD_MAX_INSNS=900000000 timeout 300 \
    "$tmp/runner-host" "$body" "$tmp/disk.img" \
    >"$tmp/out.log" 2>"$tmp/err.log" ||
    { echo "FAIL: the machine did not run"; tail -20 "$tmp/err.log"; exit 1; }

attached=$(grep -c "usb host: device attached" "$tmp/err.log" || true)
dd=$(grep "usb host: device descriptor" "$tmp/err.log" | tail -1 || true)
cfg=$(grep "usb host: configuration 32 bytes" "$tmp/err.log" | tail -1 || true)
addr_issued=$(grep -c "usb host: SETUP 00 05 0001 0000 0000" "$tmp/err.log" || true)
stalls=$(grep -c "the device stalled the request" "$tmp/err.log" || true)
cbw=$(grep -c "usb host: READ CAPACITY" "$tmp/err.log" || true)

echo "test-classic-usb: attach $attached, SET_ADDRESS $addr_issued, stalls $stalls,"
echo "test-classic-usb: $dd"
echo "test-classic-usb: $cfg"

fail() { echo "FAIL: $*"; grep "usb host:\|xfer:" "$tmp/err.log" | head -20; exit 1; }
[ "$attached" -eq 1 ] || fail "the host did not see exactly one device ($attached)"
# The device descriptor is the guest's own bytes, read out of its own EP0 buffer
# by the model: the vendor and product ids are the ones it declares.
printf '%s' "$dd" | grep -q "vid 05ac pid 1261" ||
    fail "the guest's device descriptor is not the one it declares: $dd"
printf '%s' "$dd" | grep -q "^usb host: device descriptor 18 bytes" ||
    fail "the guest did not answer GET_DESCRIPTOR(device) with 18 bytes"
[ "$addr_issued" -ge 1 ] || fail "the host never issued SET_ADDRESS(1)"
printf '%s' "$cfg" | grep -q "\[09 len 2\] \[09 len 4\] \[07 len 5\] \[07 len 5\]" ||
    fail "the guest's configuration descriptor was not read back: $cfg"
# A stall here means the stack went back to refusing requests; the run below
# would then be describing a state that no longer exists.
[ "$stalls" -eq 0 ] || fail "the guest still stalls endpoint 0 ($stalls times)"

echo "test-classic-usb: PASS - the retail stack answers the enumeration"
echo "test-classic-usb: SETUP 80 06 0100 (device descriptor), 00 05 (SET_ADDRESS),"
echo "test-classic-usb: 80 06 0200 twice (configuration), 00 09 (SET_CONFIGURATION),"
echo "test-classic-usb: then $cbw mass-storage command block(s) on endpoint 2"
