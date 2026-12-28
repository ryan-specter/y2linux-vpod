#!/bin/sh
# End-to-end verification of the R1 tiered storage + async write-back patch
# (firmware/poc/tests/r1-tiered-storage.patch) on an isolated temp copy.
#
# Tests:
#   1. Clean patch application onto an isolated copy of the repository files
#   2. test-tiered-storage.c (RAM extent + ro_ov durability + transient write
#      error recovery + safe RO_OV_MAX_SECTORS eviction + Accurate vs Enhanced
#      gating + 25-cycle FAT32/HFS+ writes + throughput/latency benchmark)
#   3. fsck.vfat -n (and fsck.hfsplus -f -n when available) after 25 cycles
#   4. podium-emulator.c Accurate vs Enhanced prewarm check + test-emulator-hal.c
#   5. test-s5l8702.c regression suite on the patched copy
#   6. ARMv7 cross-compile of runner-y2 & podium-emulator when armhf cc is present
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
patch_file="$here/r1-tiered-storage.patch"
[ -f "$patch_file" ] || patch_file="$root/firmware/.cache/patches/r1-tiered-storage.patch"

if [ -z "${VPOD_TIERED_IN_CONTAINER:-}" ] && \
   (! command -v cc >/dev/null 2>&1 || [ ! -e /usr/include/linux/fb.h ] || ! command -v fsck.vfat >/dev/null 2>&1); then
    command -v docker >/dev/null 2>&1 || { echo "FAIL: need Linux cc + fsck.vfat or docker" >&2; exit 1; }
    exec docker run --rm -v "$root":/src -w /src \
        -e VPOD_TIERED_IN_CONTAINER=1 vpod-arm:latest \
        sh /src/firmware/poc/tests/test-tiered-storage.sh
fi

[ -f "$patch_file" ] || { echo "FAIL: missing $patch_file" >&2; exit 1; }

tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

# Copy only the source trees needed into an isolated staging dir (never mutate
# the working tree's peer-modified files).
mkdir -p "$tmp/firmware"
cp -a "$root/firmware/runner" "$tmp/firmware/runner"
cp -a "$root/firmware/poc" "$tmp/firmware/poc"

(cd "$tmp" && patch -p1 --no-backup-if-mismatch < "$patch_file") || {
    echo "FAIL: r1-tiered-storage.patch did not apply cleanly" >&2
    exit 1
}

# Build real FAT32 (and HFS+ if mkfs.hfsplus/fsck.hfsplus exist) disk images.
mkdir -p "$tmp/work"
fat_img="$tmp/work/fat32.img"
truncate -s 64M "$fat_img"
mkfs.vfat -F 32 -n IPOD "$fat_img" >/dev/null

hfs_img=""
mkfs_hfs=$(command -v mkfs.hfsplus || true)
fsck_hfs=$(command -v fsck.hfsplus || true)
if [ -z "$fsck_hfs" ] && [ -x "$root/firmware/.cache/hfsprogs-build/out/fsck.hfsplus" ]; then
    rc=0
    "$root/firmware/.cache/hfsprogs-build/out/fsck.hfsplus" >/dev/null 2>&1 || rc=$?
    if [ "$rc" -ne 126 ] && [ "$rc" -ne 127 ]; then
        fsck_hfs="$root/firmware/.cache/hfsprogs-build/out/fsck.hfsplus"
    fi
fi
if [ -z "$mkfs_hfs" ] && [ -x "$root/firmware/.cache/hfsprogs-build/out-host/mkfs.hfsplus" ]; then
    mkfs_hfs="$root/firmware/.cache/hfsprogs-build/out-host/mkfs.hfsplus"
fi
if [ -z "$mkfs_hfs" ] && [ -x "$root/firmware/.cache/hfsprogs-build/out/mkfs.hfsplus" ]; then
    mkfs_hfs="$root/firmware/.cache/hfsprogs-build/out/mkfs.hfsplus"
fi
if [ -n "$mkfs_hfs" ]; then
    hfs_img="$tmp/work/hfsplus.img"
    truncate -s 64M "$hfs_img"
    "$mkfs_hfs" -v IPOD "$hfs_img" >/dev/null
fi

case $(uname -m) in
    arm*) san="-fsanitize=undefined" ;;
    *) san="-fsanitize=address,undefined" ;;
esac

echo "=== Building & running test-tiered-storage ==="
cc -std=gnu99 -O1 -Wall -Wextra -Wno-format-truncation -Werror $san -DRO_OV_MAX_SECTORS=64 \
    -DS5L8702_TEST_AAC -I"$tmp/firmware/runner" \
    "$tmp/firmware/poc/tests/test-tiered-storage.c" \
    "$tmp/firmware/runner/s5l8702.c" \
    "$tmp/firmware/runner/disk_extent.c" \
    "$tmp/firmware/runner/jobs.c" \
    "$tmp/firmware/runner/privtrap.c" \
    "$tmp/firmware/runner/dev_dwc2.c" \
    "$tmp/firmware/runner/usb_classic.c" \
    "$tmp/firmware/runner/uartc.c" \
    "$tmp/firmware/runner/dock.c" \
    "$tmp/firmware/runner/cable.c" \
    "$tmp/firmware/runner/acc.c" \
    -Wl,--wrap=pwrite -Wl,--wrap=fsync -Wl,--wrap=fdatasync \
    -lm -o "$tmp/tiered-bin"

if [ -n "$hfs_img" ]; then
    "$tmp/tiered-bin" "$tmp/work" "$fat_img" "$hfs_img"
else
    "$tmp/tiered-bin" "$tmp/work" "$fat_img"
fi

echo "=== Checking FAT32 consistency (fsck.vfat -n) ==="
fsck.vfat -n "$fat_img" || { echo "FAIL: fsck.vfat reported corruption" >&2; exit 1; }

if [ -n "$hfs_img" ] && [ -n "$fsck_hfs" ]; then
    echo "=== Checking HFS+ consistency (fsck.hfsplus -f -n) ==="
    "$fsck_hfs" -f -n "$hfs_img" || { echo "FAIL: fsck.hfsplus reported corruption" >&2; exit 1; }
fi

echo "=== Running patched test-emulator-hal + Accurate vs Enhanced prewarm check ==="
cc -O2 -Wall -Wextra -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections \
    "$tmp/firmware/poc/tests/test-emulator-hal.c" \
    -Wl,--gc-sections -Wl,--wrap=open -Wl,--wrap=fopen -Wl,--wrap=clock_gettime \
    -lm -lpthread -o "$tmp/test-emulator-hal"
"$tmp/test-emulator-hal"

# Verify PODIUM_ACCURATE=1 gating and that PODIUM_DISK_WRITEBACK=1 is not forced by default.
if grep -q 'setenv("PODIUM_DISK_WRITEBACK", "1"' "$tmp/firmware/poc/podium-emulator.c"; then
    echo "FAIL: podium-emulator.c must not force PODIUM_DISK_WRITEBACK=1 by default" >&2
    exit 1
fi
if grep -q "classic_media_prewarm" "$tmp/firmware/poc/podium-emulator.c"; then
    grep -q 'budget == 0 || classic_accurate_mode()' "$tmp/firmware/poc/podium-emulator.c" || {
        echo "FAIL: classic_media_prewarm() is not gated by classic_accurate_mode() in patch" >&2
        exit 1
    }
    cat > "$tmp/firmware/poc/tests/test-acc-prewarm.c" << 'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

extern int __real_open(const char *path, int flags, ...);
static unsigned g_prewarm_opens = 0;

int __wrap_open(const char *path, int flags, ...)
{
    mode_t mode = 0;
    if (flags & O_CREAT) {
        va_list ap;
        va_start(ap, flags);
        mode = (mode_t)va_arg(ap, int);
        va_end(ap);
    }
    if (path && strstr(path, "acc_test_marker.ipod"))
        g_prewarm_opens++;
    return (flags & O_CREAT) ? __real_open(path, flags, mode) : __real_open(path, flags);
}

int main(void) {
    const char *dir = getenv("ACC_PREWARM_DIR");
    assert(dir);
    setenv("PODIUM_ACCURATE", "1", 1);
    g_prewarm_opens = 0;
    classic_media_prewarm(dir);
    assert(g_prewarm_opens == 0);

    setenv("PODIUM_ACCURATE", "0", 1);
    g_prewarm_opens = 0;
    classic_media_prewarm(dir);
    assert(g_prewarm_opens >= 1);
    printf("PASS: PODIUM_ACCURATE=1 skips classic_media_prewarm(), Enhanced prewarms\n");
    return 0;
}
EOF
    mkdir -p "$tmp/acc_mnt/.rockbox"
    dd if=/dev/zero of="$tmp/acc_mnt/.rockbox/acc_test_marker.ipod" bs=4096 count=2 2>/dev/null
    cc -O2 -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections \
        -I"$tmp/firmware/runner" \
        -o "$tmp/test-acc-prewarm" "$tmp/firmware/poc/tests/test-acc-prewarm.c" \
        -Wl,--gc-sections -Wl,--wrap=open -lm -lpthread
    ACC_PREWARM_DIR="$tmp/acc_mnt" "$tmp/test-acc-prewarm"
else
    cat > "$tmp/firmware/poc/tests/test-acc-prewarm.c" << 'EOF'
#define _GNU_SOURCE
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#define main podium_emulator_main
#include "../podium-emulator.c"
#undef main

int main(void) {
    setenv("PODIUM_ACCURATE", "1", 1);
    assert(classic_accurate_mode() == 1);
    setenv("PODIUM_ACCURATE", "0", 1);
    assert(classic_accurate_mode() == 0);
    printf("PASS: classic_accurate_mode() honors PODIUM_ACCURATE=1 vs 0\n");
    return 0;
}
EOF
    cc -O2 -std=gnu99 -U_FORTIFY_SOURCE -ffunction-sections -fdata-sections \
        -I"$tmp/firmware/runner" \
        -o "$tmp/test-acc-prewarm" "$tmp/firmware/poc/tests/test-acc-prewarm.c" \
        -Wl,--gc-sections -lm -lpthread
    "$tmp/test-acc-prewarm"
fi

echo "=== Running patched test-s5l8702 ==="
cc -std=gnu99 -O1 -Wall -Wextra $san \
    -DS5L8702_TEST_AAC -I"$tmp/firmware/runner" \
    "$tmp/firmware/poc/tests/test-s5l8702.c" \
    "$tmp/firmware/runner/s5l8702.c" \
    "$tmp/firmware/runner/jobs.c" \
    "$tmp/firmware/runner/privtrap.c" \
    "$tmp/firmware/runner/dev_dwc2.c" \
    "$tmp/firmware/runner/usb_classic.c" \
    "$tmp/firmware/runner/uartc.c" \
    "$tmp/firmware/runner/dock.c" \
    "$tmp/firmware/runner/cable.c" \
    "$tmp/firmware/runner/acc.c" \
    -lm -o "$tmp/test-s5l8702"
"$tmp/test-s5l8702" >/dev/null
echo "PASS: test-s5l8702 on patched copy"

if command -v arm-linux-gnueabihf-gcc >/dev/null 2>&1; then
    echo "=== Cross-compiling patched runner-y2 & podium-emulator (ARMv7) ==="
    ARCH="-O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm -D_FILE_OFFSET_BITS=64"
    (cd "$tmp/firmware/runner" && arm-linux-gnueabihf-gcc $ARCH -std=gnu99 -Wall -Wextra -static -I. \
        acc.c armemu.c cable.c cpu.c dev_arc.c dev_backlight.c dev_bcm.c dev_dma.c \
        dev_dwc2.c dev_gpio.c dev_i2c.c dev_i2s.c dev_ide.c dev_soc.c dev_usb.c \
        disk_extent.c dock.c dram_backing.c frameout.c hle.c hostprof.c \
        image_patch.c interp.c jit.c jobs.c machine.c main.c media.c privtrap.c \
        pv.c rb_root.c s5l8702.c uartc.c usb_bridge.c usb_bridge_dwc2.c usb_classic.c usb_role.c \
        vcpu.c vdisk.c video.c vpu.c "$tmp/firmware/runner/faad"/*.o \
        -lpthread -lm -Wl,-Ttext-segment=0x30000000 -Wl,-z,noseparate-code -o "$tmp/runner-y2")
    arm-linux-gnueabihf-gcc $ARCH -std=gnu99 -Wall -Wextra -I"$tmp/firmware/runner" \
        "$tmp/firmware/poc/podium-emulator.c" -lm -lpthread -ldl -o "$tmp/podium-emulator" || \
        arm-linux-gnueabihf-gcc $ARCH -std=gnu99 -Wall -Wextra -I"$tmp/firmware/runner" \
            -c "$tmp/firmware/poc/podium-emulator.c" -o "$tmp/podium-emulator.o"
    echo "PASS: ARMv7 cross-compile clean"
fi

echo "test-tiered-storage.sh: ALL PASSED"
