#!/bin/sh
# Checks the trap-tax boot fix without a player:
#   - S85user-debug falls back to the seed copy of y2_udebug.ko on the first
#     boot after a first-flash (S90conduit installs the seed after S85 runs).
#   - patch-boot-cmdline.py lowers the boot kernel's user_debug=31 token to
#     user_debug=0 in equal length and updates the boot-image SHA-1.
#   - boot_image_check accepts only that exact kernel change.
#   - make-flash-package.py patches BOOTIMG and refuses to publish one that
#     still carries user_debug=31.
#
# Usage: sh firmware/poc/tests/test-user-debug.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

sh -n "$root/firmware/poc/S85user-debug" || fail "S85user-debug syntax"
sh -n "$root/firmware/poc/S90conduit" || fail "S90conduit syntax"

grep -qx 'MODULE=/data/podium/y2_udebug.ko' "$root/firmware/poc/S85user-debug" ||
    fail "S85user-debug lost the /data module path"
grep -q 'seed/podium/y2_udebug.ko' "$root/firmware/poc/S85user-debug" ||
    fail "S85user-debug has no fallback to the seed module"
pass "S85user-debug falls back to the seed module"

grep -q 'patch-boot-cmdline.py' "$root/firmware/make-flash-package.py" ||
    fail "make-flash-package does not invoke the boot cmdline patch"
grep -q 'user_debug=31 (or lost user_debug=0)' "$root/firmware/make-flash-package.py" ||
    fail "make-flash-package does not verify the fast boot cmdline"
pass "package builder wires and verifies the boot cmdline patch"

python3 - "$root" "$tmp" <<'PY'
import hashlib
import struct
import subprocess
import sys
from pathlib import Path

root = Path(sys.argv[1])
tmp = Path(sys.argv[2])
sys.path.insert(0, str(root / "firmware"))
import boot_image_check

PAGE = 2048
# Kernel blob: an MTK wrapper followed by a fake zImage whose appended
# device tree holds the slow token once.
fdt = bytearray(0x40)
fdt[0:4] = b"\xd0\x0d\xfe\xed"
fdt[4:8] = struct.pack(">I", 0x40)
token = b"console=ttyS0 user_debug=31 root=/dev/mmcblk0p2"
fdt[0x10:0x10 + len(token)] = token
kernel = b"\x88\x16\x88\x58" + b"\x00" * 508 + b"\x00" * 0x24 + b"\x18\x28\x6f\x01" + b"\x00" * 0xd8 + bytes(fdt)
ramdisk = b"\x88\x16\x88\x58" + b"\x00" * 508 + b"ramdisk"
ks = len(kernel)
rs = len(ramdisk)
ps = PAGE
hdr = bytearray(ps)
hdr[0:8] = b"ANDROID!"
struct.pack_into("<8I", hdr, 8, ks, 0x10008000, rs, 0x11000000, 0, 0x10F00000, 0x10000100, ps)
h = hashlib.sha1()
for part in (kernel, ramdisk, b""):
    h.update(part)
    h.update(struct.pack("<I", len(part)))
hdr[0x240:0x240 + 20] = h.digest()
align = lambda n: (n + ps - 1) // ps * ps
src = tmp / "BOOTIMG.img"
src.write_bytes(bytes(hdr) + kernel.ljust(align(ks), b"\0") + ramdisk.ljust(align(rs), b"\0"))
out = tmp / "BOOTIMG.patched.img"
r = subprocess.run([sys.executable, str(root / "firmware/poc/patch-boot-cmdline.py"),
                    str(src), str(out), "user_debug=31", "user_debug=0 "],
                   capture_output=True, text=True)
if r.returncode != 0:
    raise SystemExit("patch-boot-cmdline failed: " + r.stderr)
a, b = src.read_bytes(), out.read_bytes()
if len(a) != len(b):
    raise SystemExit("patched boot image length changed")
if a.count(b"user_debug=31") != 1 or b.count(b"user_debug=31") != 0:
    raise SystemExit("user_debug=31 was not removed exactly once")
if b.count(b"user_debug=0 ") != 1:
    raise SystemExit("user_debug=0 was not written")
if a[0x240:0x254] == b[0x240:0x254]:
    raise SystemExit("boot image SHA-1 was not refreshed")
# The check accepts the exact kernel fix and rejects any other change.
hk = kernel
bk = kernel.replace(b"user_debug=31", b"user_debug=0 ", 1)
if not boot_image_check.kernel_cmdline_fix(hk, bk):
    raise SystemExit("boot_image_check rejects the exact user_debug fix")
if boot_image_check.kernel_cmdline_fix(hk, bk + b"X"):
    raise SystemExit("boot_image_check accepts an extra kernel byte")
if boot_image_check.kernel_cmdline_fix(hk, hk):
    raise SystemExit("boot_image_check treats an unchanged kernel as a fix")
print("PASS: boot cmdline patch and kernel-change check")
PY

echo "test-user-debug: ok"
