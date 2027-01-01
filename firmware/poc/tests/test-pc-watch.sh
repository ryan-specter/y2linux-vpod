#!/bin/sh
# test-pc-watch: the watched-pc counter counts entries at the configured address
# and costs nothing when it is off.
#
# 0x08000194 is the pc the boot is at after 4096 instructions, so a short run
# reaches it without needing a full boot. The check is two runs of the same
# machine: with VPOD_PC_HIT the counter must report at least one entry, without
# it no "pc hit:" line may appear at all.
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac
ROOT=$(cd "$(dirname "$0")/../../.." && pwd)
cd "$ROOT"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
body=firmware/guest/classic-2.0.5/reprise.bin
[ -f "$body" ] || { echo "test-pc-watch: SKIP - no guest body"; exit 0; }
echo "test-pc-watch: building the production machine for this host"
( cd firmware/runner && cc $arm_flags -O2 -std=gnu99 -D_FILE_OFFSET_BITS=64 -I. acc.c armemu.c cable.c cpu.c \
    dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c \
    dev_ide.c dev_soc.c dev_usb.c disk_extent.c dock.c dram_backing.c frameout.c hle.c \
    hostprof.c image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c pv.c rb_root.c \
    s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c vcpu.c vdisk.c video.c faad/*.o -lpthread -lm -o "$tmp/runner" ) \
    >"$tmp/build.log" 2>&1 || { tail -5 "$tmp/build.log"; echo "FAIL: build"; exit 1; }

run() { VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=64 VPOD_MAX_INSNS=6000000 \
        timeout 120 "$tmp/runner" "$body" /dev/null 2>&1 || true; }

out=$(VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=64 VPOD_MAX_INSNS=6000000 \
      VPOD_PC_HIT=0x08000194 timeout 120 "$tmp/runner" "$body" /dev/null 2>&1 || true)
hits=$(printf '%s\n' "$out" | grep -c "pc hit: 08000194 entry" || true)
[ "$hits" -ge 1 ] || { echo "FAIL: the watched pc was never counted"; printf '%s\n' "$out" | grep "pc hit" | head -3; exit 1; }
printf '%s\n' "$out" | grep -q "pc hit: DIEPCTL1=" || { echo "FAIL: no register dump at the hit"; exit 1; }
printf '%s\n' "$out" | grep -qE "pcwatch=[1-9]" || { echo "FAIL: the status line does not carry the count"; exit 1; }

off=$(VPOD_MACHINE=classic VPOD_CLASSIC_RAM_MB=64 VPOD_MAX_INSNS=6000000 \
      timeout 120 "$tmp/runner" "$body" /dev/null 2>&1 || true)
if printf '%s\n' "$off" | grep -q "pc hit"; then
    echo "FAIL: the watch is on without VPOD_PC_HIT"
    exit 1
fi
printf '%s\n' "$off" | grep -q "pcwatch=0" || { echo "FAIL: a run without the watch reports a count"; exit 1; }
echo "test-pc-watch: PASS - $hits entry, register dump, and a silent run with the watch off"
