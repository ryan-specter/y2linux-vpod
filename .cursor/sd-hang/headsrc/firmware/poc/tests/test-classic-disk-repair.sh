#!/bin/sh
# The Classic guest panics when its disk names no firmware image: resource
# volume 4 (the fonts) never mounts, the font registry stays empty, and the
# font lookup returns the NULL the guest then calls through (PC 0x0817b444).
# tools/classic-disk-repair is the fix; this test drives it on a small disk
# built to the same broken shape the player's image has, and proves the repair
# is exact, idempotent and leaves the data volume byte for byte alone.
#
# Small on purpose: the tool's contract is block arithmetic and a FAT boot
# sector, not the 364 MB image. The repair of the real image is measured in
# docs/evidence/classic-disk-repair-20261211/.
set -eu
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

python3 - "$tmp" <<'PY'
import struct, sys
d = sys.argv[1]
BLOCK, SECTOR = 4096, 512
total = 24 << 20
fw_len = 4 << 20
dv_off = 5000 * BLOCK
with open(d + "/disk.img", "wb") as f:
    f.truncate(total)
    mbr = bytearray(SECTOR)
    # the broken shape the player's image has: the volume entry names a block
    # that is not the volume, and the firmware entry names a block with no image
    for slot, (t, start, size) in enumerate(((0x0C, 1000, 6000), (0x3F, 63, 100))):
        e = 446 + slot * 16
        mbr[e + 4] = t
        struct.pack_into("<I", mbr, e + 8, start)
        struct.pack_into("<I", mbr, e + 12, size)
    mbr[510:512] = b"\x55\xaa"
    f.seek(0); f.write(mbr)
    boot = bytearray(SECTOR)
    boot[0:3] = b"\xeb\x58\x90"
    boot[3:11] = b"MSDOS5.0"
    struct.pack_into("<H", boot, 11, SECTOR)
    boot[13] = 8
    struct.pack_into("<I", boot, 32, (total - dv_off) // SECTOR)
    boot[510:512] = b"\x55\xaa"
    f.seek(dv_off); f.write(boot)
    f.seek(dv_off + SECTOR); f.write(b"library bytes that must not move")
with open(d + "/fw.bin", "wb") as f:
    f.write(b"\0" * 0x100 + b"]ih[" + b"\x11" * (fw_len - 0x104))
PY

echo "test-classic-disk-repair: check the broken disk is named"
if "$root/tools/classic-disk-repair" "$tmp/disk.img" --firmware "$tmp/fw.bin" --check >"$tmp/check.log" 2>&1; then
    echo "FAIL: the broken disk passed --check"; cat "$tmp/check.log"; exit 1
fi
grep -q "^needs repair" "$tmp/check.log" || { cat "$tmp/check.log"; echo "FAIL: no 'needs repair' verdict"; exit 1; }

echo "test-classic-disk-repair: repair it"
"$root/tools/classic-disk-repair" "$tmp/disk.img" --firmware "$tmp/fw.bin" >"$tmp/repair.log" 2>&1 ||
    { cat "$tmp/repair.log"; echo "FAIL: the repair failed"; exit 1; }
grep -q "volume bytes unchanged" "$tmp/repair.log" ||
    { cat "$tmp/repair.log"; echo "FAIL: the repair did not report the volume unchanged"; exit 1; }

echo "test-classic-disk-repair: the bytes the OS parses are now right"
python3 - "$tmp" <<'PY' || exit 1
import struct, sys
d = sys.argv[1]
BLOCK = 4096
disk = open(d + "/disk.img", "rb")
mbr = disk.read(512)
if mbr[510:512] != b"\x55\xaa":
    raise SystemExit("FAIL: the signature moved")
def ent(i):
    e = 446 + i * 16
    return mbr[e + 4], struct.unpack_from("<I", mbr, e + 8)[0], struct.unpack_from("<I", mbr, e + 12)[0]
type0, start0, size0 = ent(0)
type1, start1, size1 = ent(1)
if (type0, start0) != (0x0C, 5000):
    raise SystemExit("FAIL: entry 0 is type 0x%02x start %d, not the volume" % (type0, start0))
if type1 != 0x3F or start1 != 1 or size1 != 1024:
    raise SystemExit("FAIL: entry 1 is type 0x%02x start %d size %d" % (type1, start1, size1))
disk.seek(1 * BLOCK + 0x100)
if disk.read(4) != b"]ih[":
    raise SystemExit("FAIL: no firmware header at block 1")
disk.seek(5000 * BLOCK)
if disk.read(512)[0:3] != b"\xeb\x58\x90":
    raise SystemExit("FAIL: the volume's boot sector changed")
print("entries and header agree")
PY

echo "test-classic-disk-repair: the repaired disk passes --check, and a second run writes nothing"
"$root/tools/classic-disk-repair" "$tmp/disk.img" --firmware "$tmp/fw.bin" --check >"$tmp/check2.log" 2>&1 ||
    { cat "$tmp/check2.log"; echo "FAIL: the repaired disk still needs repair"; exit 1; }
grep -q "^ok:" "$tmp/check2.log" || { cat "$tmp/check2.log"; echo "FAIL: no 'ok' verdict"; exit 1; }
md5_before=$(md5sum "$tmp/disk.img" | cut -d' ' -f1)
"$root/tools/classic-disk-repair" "$tmp/disk.img" --firmware "$tmp/fw.bin" >"$tmp/repair2.log" 2>&1 ||
    { cat "$tmp/repair2.log"; echo "FAIL: the second repair failed"; exit 1; }
md5_after=$(md5sum "$tmp/disk.img" | cut -d' ' -f1)
[ "$md5_before" = "$md5_after" ] ||
    { echo "FAIL: a second repair rewrote the disk ($md5_before -> $md5_after)"; exit 1; }

echo "test-classic-disk-repair: an image without the header is refused"
python3 -c "import sys; f=open(sys.argv[1],'wb'); f.write(b'\0'*(4<<20))" "$tmp/notfw.bin"
if "$root/tools/classic-disk-repair" "$tmp/disk.img" --firmware "$tmp/notfw.bin" >"$tmp/refuse.log" 2>&1; then
    echo "FAIL: a non-firmware file was accepted"; cat "$tmp/refuse.log"; exit 1
fi
grep -q "not a firmware image" "$tmp/refuse.log" ||
    { cat "$tmp/refuse.log"; echo "FAIL: the refusal does not name the reason"; exit 1; }

echo "test-classic-disk-repair: ok"
