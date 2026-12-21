#!/bin/sh
# Checks iridium-vpod's hfs_write_mode: which Mac-formatted vPod volumes Linux
# may write (extensions, games, the name) and which stay read-only.
#
# What it proves, on hand-built HFS+ headers at a non-zero partition offset:
# a clean volume without a journal is "rw"; a clean journaled volume is
# "force" when its journal still needs initialising or holds nothing
# (start == end, in either byte order); a journal with entries, an external
# journal, a dirty, inconsistent or locked volume is refused with a reason.
#
# The headers are written by python3 so the test needs no mkfs.hfsplus. What
# it does not prove: that the kernel then mounts and writes the volume, or
# what the Mac does afterwards (measured on the player on 2026-12-20 with
# mkfs.hfsplus -J and fsck.hfsplus -n; see journal/2026-12-21.md).
#
# Usage: sh firmware/poc/tests/test-hfs-write-mode.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

# Pull the byte readers and hfs_write_mode out of the script under test, so
# the test runs the shipped code rather than a copy.
awk '/^(le64_at|be32_at|hfs_write_mode)\(\) \{/{p=1} p{print} p&&/^\}/{p=0}' \
    "$poc/iridium-vpod" > "$tmp/lib.sh"
grep -q '^hfs_write_mode()' "$tmp/lib.sh" || fail "hfs_write_mode not found in iridium-vpod"
RUN=$tmp
. "$tmp/lib.sh"

base=1048576
# make IMAGE ATTRIBUTES JIB_FLAGS JOURNAL(none|le|be) START END
make() {
    python3 -I - "$@" "$base" <<'EOF'
import struct, sys
path, attr, flags, kind, start, end, base = sys.argv[1:]
attr, flags, start, end, base = int(attr, 0), int(flags, 0), int(start), int(end), int(base)
img = bytearray(base + 65536)
vh = base + 1024
img[vh:vh + 4] = b"H+\x00\x04"
struct.pack_into(">I", img, vh + 4, attr)
struct.pack_into(">I", img, vh + 12, 2)          # journal info block number
struct.pack_into(">I", img, vh + 40, 4096)       # block size
jib = base + 2 * 4096
struct.pack_into(">I", img, jib, flags)
struct.pack_into(">Q", img, jib + 36, 0x3000)    # journal offset in the volume
j = base + 0x3000
if kind == "le":
    struct.pack_into("<IIQQ", img, j, 0x4A4E4C78, 0x12345678, start, end)
elif kind == "be":
    struct.pack_into(">IIQQ", img, j, 0x4A4E4C78, 0x12345678, start, end)
open(path, "wb").write(img)
EOF
}

# expect NAME WANT ATTRIBUTES JIB_FLAGS JOURNAL START END
expect() {
    name=$1 want=$2
    shift 2
    make "$tmp/$name.img" "$@"
    DEV=$tmp/$name.img
    if got=$(hfs_write_mode "$DEV" "$base"); then :; else got="ro: $got"; fi
    case "$got" in
    "$want"*) echo "ok: $name -> $got" ;;
    *) fail "$name: wanted '$want', got '$got'" ;;
    esac
}

clean=0x100 journaled=0x2100
expect plain-clean       rw     $clean     0x1 none 0 0
expect journal-needinit  force  $journaled 0x5 none 0 0
expect journal-empty-le  force  $journaled 0x1 le 4096 4096
expect journal-empty-be  force  $journaled 0x1 be 512 512
expect journal-entries   "ro: the journal holds" $journaled 0x1 le 4096 12288
expect journal-external  "ro: the journal is on another" $journaled 0x3 le 0 0
expect journal-garbage   "ro: unrecognised journal" $journaled 0x1 none 0 0
expect dirty             "ro: the volume was not unmounted" 0x0 0x1 none 0 0
expect inconsistent      "ro: the volume is marked" 0x900 0x1 none 0 0
expect software-locked   "ro: the volume is locked" 0x8100 0x1 none 0 0
expect hardware-locked   "ro: the volume is locked" 0x180 0x1 none 0 0
echo "test-hfs-write-mode: ok"
