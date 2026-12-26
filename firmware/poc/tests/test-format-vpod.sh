#!/bin/sh
# Checks that iridium-format-vpod stages the vPod FAT32 volume with 4096-byte
# sectors. The guest's USB mass-storage LUN presents 4096-byte logical blocks,
# and macOS refuses a FAT volume whose BPB sector size does not match (512).
# Also proves the backup boot sector, backup FSInfo and FAT mark follow that
# sector size, and the sparse metadata copy reaches the image. The second run
# exercises the existing-MBR branch after the first writes the MBR.
#
# Usage: sh firmware/poc/tests/test-format-vpod.sh
set -eu
export IRIDIUM_SPLIT_MIN_CARD_MB=0    # the images here are small

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
root=$(cd "$poc/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

if ! command -v mkfs.fat >/dev/null 2>&1; then
    echo "skip: mkfs.fat is not installed"
    exit 0
fi
if ! command -v python3 >/dev/null 2>&1; then
    echo "skip: python3 is not installed"
    exit 0
fi
mkfs=$(command -v mkfs.fat)
img="$tmp/vpod.img"
# 360 MiB: after the 16 MiB firmware head the volume is over the 256 MiB
# minimum for FAT32 with 4096-byte sectors (65525 clusters).
truncate -s 360M "$img"

run_format() {
    if ! IRIDIUM_FORMAT_SLICE_TEST=1 IRIDIUM_FORMAT_IMG="$img" \
        IRIDIUM_MKFS_FAT="$mkfs" IRIDIUM_VPOD=/nonexistent \
        IRIDIUM_LIBRARY=/nonexistent \
        sh "$poc/iridium-format-vpod" --yes >"$tmp/out" 2>&1; then
        cat "$tmp/out" >&2
        fail "iridium-format-vpod failed"
    fi
    grep -q "FAT32 formatted" "$tmp/out" || fail "no FAT32 formatted line: $(cat "$tmp/out")"
}

check_image() {
    python3 - "$img" <<'PY' || fail "the staged volume is not 4096-byte FAT32"
import struct, sys
path = sys.argv[1]
with open(path, "rb") as f:
    mbr = f.read(512)
    assert mbr[510:512] == b"\x55\xaa", "no MBR signature"
    ptype = mbr[466]
    start, size = struct.unpack_from("<II", mbr, 470)
    assert ptype == 0x0B and start == 32768, (ptype, start)
    base = start * 512
    f.seek(base)
    boot = f.read(512)
    assert boot[510:512] == b"\x55\xaa", "no boot signature"
    bps = struct.unpack_from("<H", boot, 11)[0]
    assert bps == 4096, f"BPB_BytsPerSec={bps}, expected 4096"
    assert struct.unpack_from("<I", boot, 28)[0] == 4096, "hidden sectors"
    assert boot[82:87] == b"FAT32", "not a FAT32 boot sector"
    assert boot[52:55] == b"FAT", "the iPod FAT mark is missing"
    spc = boot[13]
    rsvd = struct.unpack_from("<H", boot, 14)[0]
    nfat = boot[16]
    fatsz = struct.unpack_from("<I", boot, 36)[0]
    total = struct.unpack_from("<I", boot, 32)[0]
    assert spc >= 1 and nfat == 2 and rsvd >= 1 and fatsz > 0, (spc, rsvd, nfat, fatsz)
    assert total == (size * 512) // bps, (total, size, bps)
    # The backup boot sector and backup FSInfo sit six and seven logical
    # sectors in, each bps bytes (not 512).
    f.seek(base + 6 * bps)
    backup = f.read(512)
    assert backup == boot, "backup boot sector does not match the boot sector"
    f.seek(base + bps)
    assert f.read(4) == b"RRaA", "FSInfo is not at logical sector 1"
    f.seek(base + 7 * bps)
    assert f.read(4) == b"RRaA", "backup FSInfo is not at logical sector 7"
    # Both FATs were copied from the scratch file into the image.
    f.seek(base + rsvd * bps)
    fat1 = f.read(16)
    assert (int.from_bytes(fat1[0:4], "little") & 0x0FFFFFFF) == 0x0FFFFFF8, fat1.hex()
    f.seek(base + (rsvd + fatsz) * bps)
    assert f.read(16) == fat1, "the second FAT was not copied correctly"
PY
}

# First run on a blank partition: builds the MBR, then the 4096-byte FAT32
# volume at sector 32768.
run_format
check_image
# Second run over the resulting MBR/FAT32 layout takes the existing-MBR path.
run_format
check_image

# iridium-split stage formats the vPod side itself; it must also use 4096-byte
# sectors and put the backup boot sector and FSInfo at logical sectors 6/7,
# while Y2Linux keeps 512-byte sectors.
if command -v sfdisk >/dev/null 2>&1; then
    card="$tmp/card.img"
    truncate -s 900M "$card"
    if ! IRIDIUM_SPLIT_CARD="$card" IRIDIUM_SPLIT_STATE="$tmp/state" \
        IRIDIUM_MKFS_FAT="$mkfs" IRIDIUM_FATMOVE=/nonexistent \
        IRIDIUM_SPLIT_MIN_SIDE=200000 IRIDIUM_VPOD=/nonexistent \
        IRIDIUM_PODIUM_USB=/nonexistent IRIDIUM_PODIUM_LIBRARY=/nonexistent \
        sh "$poc/iridium-split" stage 50 >"$tmp/stage.out" 2>&1; then
        cat "$tmp/stage.out" >&2
        fail "iridium-split stage failed"
    fi
    python3 - "$card" <<'PY' || fail "split stage did not make a 4096-byte vPod volume"
import struct, sys
with open(sys.argv[1], "rb") as f:
    mbr = f.read(512)
    p1_start = struct.unpack_from("<I", mbr, 454)[0]
    p2_start = struct.unpack_from("<I", mbr, 470)[0]
    f.seek(p2_start * 512)
    ipod = f.read(512)
    assert ipod[510:512] == b"\x55\xaa", "vPod MBR missing"
    dstart, _ = struct.unpack_from("<II", ipod, 470)
    assert dstart == 32768, dstart
    base = (p2_start + dstart) * 512
    f.seek(base)
    boot = f.read(512)
    assert struct.unpack_from("<H", boot, 11)[0] == 4096, "vPod BPB sector size"
    assert struct.unpack_from("<I", boot, 28)[0] == 4096, "vPod hidden sectors"
    assert boot[52:55] == b"FAT", "vPod FAT mark missing"
    f.seek(base + 6 * 4096)
    assert f.read(512) == boot, "vPod backup boot sector not at logical sector 6"
    f.seek(base + 4096)
    assert f.read(4) == b"RRaA", "FSInfo not at logical sector 1"
    f.seek(base + 7 * 4096)
    assert f.read(4) == b"RRaA", "backup FSInfo not at logical sector 7"
    f.seek(p1_start * 512)
    assert struct.unpack_from("<H", f.read(512), 11)[0] == 512, "Y2Linux volume changed sector size"
PY
    echo "split stage 4096 check: ok"
    # The setup page can choose Mac for the vPod side: the vPod partition
    # carries an HFS+ volume (MBR type 0xAF) while Y2Linux stays 512-byte FAT32.
    mkfs_hfs=${IRIDIUM_MKFS_HFS:-"$root/firmware/.cache/hfsprogs-build/out-host/mkfs.hfsplus"}
    if [ -x "$mkfs_hfs" ]; then
        # S02 runs before S90 loads the HFS+ modules. The stage must load them
        # itself before it formats, or the mount fails after the card is wiped.
        mkdir -p "$tmp/kmod"
        : > "$tmp/kmod/nls_utf8.ko"
        : > "$tmp/kmod/hfsplus.ko"
        printf '#!/bin/sh\necho "$*" >> "$INSMOD_LOG"\ncase "$1" in *hfsplus.ko) echo iridium-1 > "$IRIDIUM_HFS_DRIVER" ;; esac\n' > "$tmp/insmod"
        chmod +x "$tmp/insmod"
        mcard="$tmp/card-mac.img"
        truncate -s 900M "$mcard"
        if ! PATH="$tmp:$PATH" \
            IRIDIUM_SPLIT_CARD="$mcard" IRIDIUM_SPLIT_STATE="$tmp/state-mac" \
            IRIDIUM_KMOD="$tmp/kmod" IRIDIUM_HFS_DRIVER="$tmp/hfs-loaded" \
            INSMOD_LOG="$tmp/insmod.log" \
            IRIDIUM_MKFS_FAT="$mkfs" IRIDIUM_MKFS_HFS="$mkfs_hfs" \
            IRIDIUM_FATMOVE=/nonexistent IRIDIUM_SPLIT_MIN_SIDE=200000 \
            IRIDIUM_VPOD=/nonexistent IRIDIUM_PODIUM_USB=/nonexistent \
            IRIDIUM_PODIUM_LIBRARY=/nonexistent \
            sh "$poc/iridium-split" stage 50 mac >"$tmp/stage-mac.out" 2>&1; then
            cat "$tmp/stage-mac.out" >&2
            fail "iridium-split stage mac failed"
        fi
        python3 - "$mcard" <<'PY' || fail "split stage mac did not make an HFS+ vPod volume"
import struct, sys
with open(sys.argv[1], "rb") as f:
    mbr = f.read(512)
    p1_start = struct.unpack_from("<I", mbr, 454)[0]
    p2_start = struct.unpack_from("<I", mbr, 470)[0]
    assert mbr[466] == 0xDA, ("card vPod partition type", hex(mbr[466]))
    f.seek(p2_start * 512)
    ipod = f.read(512)
    assert ipod[510:512] == b"\x55\xaa", "vPod MBR missing"
    assert ipod[466] == 0xAF, "vPod data partition is not HFS+"
    dstart, _ = struct.unpack_from("<II", ipod, 470)
    assert dstart == 32768, dstart
    base = (p2_start + dstart) * 512
    f.seek(base + 1024)
    hdr = f.read(512)
    assert hdr[0:2] == b"H+", "no HFS+ volume header"
    bsize, btotal = struct.unpack_from(">II", hdr, 40)
    assert bsize == 4096 and btotal > 0, (bsize, btotal)
    f.seek(p1_start * 512)
    assert struct.unpack_from("<H", f.read(512), 11)[0] == 512, "Y2Linux volume changed sector size"
PY
        echo "split stage mac (HFS+) check: ok"
        [ "$(cat "$tmp/insmod.log" 2>/dev/null | tr '\n' ' ')" = "$tmp/kmod/nls_utf8.ko $tmp/kmod/hfsplus.ko " ] ||
            fail "split stage mac did not load nls_utf8 then hfsplus: $(cat "$tmp/insmod.log" 2>/dev/null)"
        [ "$(cat "$tmp/hfs-loaded" 2>/dev/null)" = iridium-1 ] ||
            fail "split stage mac did not see the loaded HFS+ driver"
        echo "split stage mac module load: ok"
        # Without the fixed driver the stage must not wipe or partition the card.
        mcard2="$tmp/card-mac-nodrv.img"
        truncate -s 900M "$mcard2"
        printf KEEP | dd of="$mcard2" bs=1 seek=0 conv=notrunc 2>/dev/null
        if IRIDIUM_SPLIT_CARD="$mcard2" IRIDIUM_SPLIT_STATE="$tmp/state-mac-nodrv" \
            IRIDIUM_KMOD="$tmp/no-kmod" IRIDIUM_HFS_DRIVER="$tmp/no-hfs" \
            IRIDIUM_MKFS_FAT="$mkfs" IRIDIUM_MKFS_HFS="$mkfs_hfs" \
            IRIDIUM_FATMOVE=/nonexistent IRIDIUM_SPLIT_MIN_SIDE=200000 \
            IRIDIUM_VPOD=/nonexistent IRIDIUM_PODIUM_USB=/nonexistent \
            IRIDIUM_PODIUM_LIBRARY=/nonexistent \
            sh "$poc/iridium-split" stage 50 mac >"$tmp/stage-mac-nodrv.out" 2>&1; then
            fail "split stage mac ran without the HFS+ driver"
        fi
        [ "$(dd if="$mcard2" bs=1 count=4 2>/dev/null)" = KEEP ] ||
            fail "split stage mac changed the card without the HFS+ driver"
        echo "split stage mac missing driver: card left untouched"
    else
        echo "note: no host mkfs.hfsplus; split stage mac check not run"
    fi
else
    echo "note: sfdisk is not installed; split stage check not run"
fi

# podium-drive format (drive-file layout) uses the same 4096-byte sectors,
# hidden-sector count in logical sectors, and backup boot sector placement.
pdcard="$tmp/pdcard"
mkdir -p "$pdcard/.vpod"
printf 'firmware' > "$tmp/fw.bin"
truncate -s 320M "$tmp/drive.img"
if ! PODIUM_CARD="$pdcard" PODIUM_DRIVE_IMG="$pdcard/.vpod/iPod.img" \
    PODIUM_PARTITION="$tmp/not-a-device" PODIUM_FIRMWARE="$tmp/fw.bin" \
    IRIDIUM_MKFS_FAT="$mkfs" \
    sh "$poc/podium-drive" format "$tmp/drive.img" >"$tmp/podium-drive.out" 2>&1; then
    cat "$tmp/podium-drive.out" >&2
    fail "podium-drive format failed"
fi
python3 - "$tmp/drive.img" <<'PY' || fail "podium-drive format is not 4096-byte FAT32"
import struct, sys
with open(sys.argv[1], "rb") as f:
    mbr = f.read(512)
    start, size = struct.unpack_from("<II", mbr, 470)
    assert start == 32768, start
    base = start * 512
    f.seek(base)
    boot = f.read(512)
    assert struct.unpack_from("<H", boot, 11)[0] == 4096, "BPB sector size"
    assert struct.unpack_from("<I", boot, 28)[0] == 4096, "hidden sectors not in logical sectors"
    assert boot[52:55] == b"FAT", "FAT mark missing"
    f.seek(base + 6 * 4096)
    assert f.read(512) == boot, "backup boot sector not at logical sector 6"
    f.seek(base + 4096)
    assert f.read(4) == b"RRaA", "FSInfo not at logical sector 1"
PY
echo "podium-drive format 4096 check: ok"

echo "test-format-vpod: ok"
