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
setups=$(grep -c "usb host: SETUP 80 06 0100 0000 0040" "$tmp/err.log" || true)
teardown=$(grep -c "re-enumerating" "$tmp/err.log" || true)
summary=$(grep "usb host: .*session summary" "$tmp/err.log" | tail -1 || true)
delivered=$(printf '%s\n' "$summary" |
    sed -n 's/.*, \([0-9][0-9]*\) setups delivered$/\1/p')
stalls=$(grep -c "the device stalled the request" "$tmp/err.log" || true)

echo "test-classic-usb: attach $attached, device-descriptor SETUP $setups," \
     "teardowns $teardown, setups delivered ${delivered:-0}, " \
     "stalls $stalls"
[ -n "$summary" ] && echo "test-classic-usb: $summary"

fail() { echo "FAIL: $*"; grep "usb host:\|usb reg:" "$tmp/err.log" | head -20; exit 1; }
[ "$attached" -eq 1 ] || fail "the host did not see exactly one device ($attached)"
[ "$setups" -ge 1 ] || fail "the host never issued GET_DESCRIPTOR(device)"
[ "$teardown" -eq 0 ] || fail "the guest left the bus ($teardown re-enumerations)"
[ "${delivered:-0}" -ge 1 ] || fail "the core delivered no setup into guest memory"
# The stack reads the request and refuses it on purpose: it stalls endpoint 0
# with no transfer armed, which is a decision, not a driver that missed the
# request. If this drops to zero the refusal moved and the trace above is stale.
[ "$stalls" -ge 1 ] || fail "the guest never stalled endpoint 0: the refusal moved"

echo "test-classic-usb: PASS - the retail stack keeps the port up, takes the" \
     "setup, and refuses it with a stall on endpoint 0"
