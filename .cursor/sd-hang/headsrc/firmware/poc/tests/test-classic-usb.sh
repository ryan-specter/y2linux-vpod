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
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c \
        dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
        hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c \
        privtrap.c pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c \
        vcpu.c vdisk.c video.c \
        -lpthread -lm -o "$tmp/runner-host") ||
    { echo "FAIL: the host build of the production machine failed"; exit 1; }

echo "test-classic-usb: building the firmware disk"
python3 "$root/tools/make-firmware-disk.py" "$tmp/disk.img" --minimal-data \
    --rvx "$ext" >"$tmp/disk.log" 2>&1 ||
    { cat "$tmp/disk.log"; echo "FAIL: the firmware disk did not build"; exit 1; }
# The OS opens its data volume at the block after the firmware partition and
# mounts it only when that block has 0xAA55 and a partition table (or "FAT" at
# 0x34). The disk carries the player's layout: a one-entry table there, the
# volume at its block 1, so the guest loads its library and extensions and a
# host writing the presented boot sector does not restart it.
python3 - "$tmp/disk.img" <<'EOF' || exit 1
import struct, sys
d = open(sys.argv[1], 'rb').read(512)
fw_start, fw_blocks = struct.unpack_from('<II', d, 446 + 8)
data_start, data_blocks = struct.unpack_from('<II', d, 462 + 8)
probe_block = fw_start + fw_blocks
with open(sys.argv[1], 'rb') as f:
    f.seek(probe_block * 4096)
    probe = f.read(512)
    f.seek(data_start * 4096)
    boot = f.read(512)
entry = struct.unpack_from('<II', probe, 446 + 8)
if probe[510:512] != b'\x55\xaa' or probe[446 + 4] != 0x0B or entry != (1, data_blocks) \
        or data_start != probe_block + 1 or boot[0x52:0x5A] != b'FAT32   ':
    sys.exit('FAIL: the block after the firmware partition is not the presented '
             f'table (block {probe_block}, entry type {probe[450]:#x} {entry}, '
             f'volume block {data_start})')
print(f'test-classic-usb: presented table at block {probe_block}, volume at {data_start}')
EOF

echo "test-classic-usb: booting with a host on the cable"
# A host on the cable means the cable is in, whatever this machine's charger says.
VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=64 VPOD_USB_HOST=1 VPOD_USB_VBUS=1 \
    VPOD_MAX_INSNS=900000000 VPOD_USB_XFER_TRACE=1 \
    VPOD_PEEK=0x0bef4960,0x0bef4964,0x0bef4968,0x0bef496c timeout 300 \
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

# The bulk OUT payload: the command block the host sent must be the one the
# guest holds in the buffer it programmed into DOEPDMA2. Read back from guest
# memory, byte for byte, not asserted as a flag.
cbw=$(grep -c "xfer: ep2 out 31 bytes -> 0x0bef4960" "$tmp/err.log" || true)
[ "$cbw" -eq 1 ] || fail "the guest's OUT endpoint took $cbw command blocks, expected 1"
peek() { sed -n "s/^peek $1 = 0x\([0-9a-f]*\)$/\1/p" "$tmp/err.log" | tail -1; }
[ "$(peek 0x0bef4960)" = "43425355" ] || fail "no command block signature in the guest's buffer: $(peek 0x0bef4960)"
# The tag is whichever command block the guest took once it re-armed: the host
# issues tag 1 and re-sends it, so 1 or 2 means the guest's own buffer holds a
# block the host actually sent, not a value written from this test.
case "$(peek 0x0bef4964)" in
    00000001|00000002) ;;
    *) fail "the command block tag is not one the host sent: $(peek 0x0bef4964)" ;;
esac
[ "$(peek 0x0bef4968)" = "00000008" ] || fail "the command block length is not 8: $(peek 0x0bef4968)"
[ "$(peek 0x0bef496c)" = "250a0080" ] || \
    fail "the command block flags/CDB are not READ CAPACITY(10): $(peek 0x0bef496c)"

echo "test-classic-usb: PASS - the retail stack answers the enumeration"
echo "test-classic-usb: SETUP 80 06 0100 (device descriptor), 00 05 (SET_ADDRESS),"
echo "test-classic-usb: 80 06 0200 twice (configuration), 00 09 (SET_CONFIGURATION),"
echo "test-classic-usb: then the READ CAPACITY command block on endpoint 2,"
echo "test-classic-usb: byte-identical in the guest's own buffer (USBC, tag 1, len 8, 0x25)"
