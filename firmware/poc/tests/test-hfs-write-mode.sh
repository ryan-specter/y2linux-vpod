#!/bin/sh
# Checks iridium-vpod's hfs_write_mode: which Mac-formatted vPod volumes Linux
# may write (extensions, games, the name) and which stay read-only.
#
# What it proves, on hand-built HFS+ headers at a non-zero partition offset:
# a clean volume is "rw"; a clean journaled volume (needing init, empty in
# either byte order, with entries, external or with an odd header) is made
# writable by turning its journal off, with the journaled bit cleared and the
# journal info block pointer zeroed in both volume headers; a dirty,
# inconsistent or locked volume is refused with a reason.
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
awk '/^(le64_at|be32_at|be32_put|hfs_write_mode|hfs_clear_stale_inconsistent)\(\) \{/{p=1} p{print} p&&/^\}/{p=0}' \
    "$poc/iridium-vpod" > "$tmp/lib.sh"
grep -q '^hfs_write_mode()' "$tmp/lib.sh" || fail "hfs_write_mode not found in iridium-vpod"
grep -q '^hfs_clear_stale_inconsistent()' "$tmp/lib.sh" || fail "hfs_clear_stale_inconsistent not found in iridium-vpod"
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
struct.pack_into(">I", img, vh + 44, 16)         # block count: 64 KiB volume
jib = base + 2 * 4096
struct.pack_into(">I", img, jib, flags)
struct.pack_into(">Q", img, jib + 36, 0x3000)    # journal offset in the volume
j = base + 0x3000
if kind == "le":
    struct.pack_into("<IIQQ", img, j, 0x4A4E4C78, 0x12345678, start, end)
elif kind == "be":
    struct.pack_into(">IIQQ", img, j, 0x4A4E4C78, 0x12345678, start, end)
img[base + 65536 - 1024:base + 65536 - 512] = img[vh:vh + 512]   # alternate header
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
    # A clean journaled volume now mounts rw: the journal must be off in both
    # volume headers, so the Mac and Linux both see a non-journaled volume.
    if [ "$want" = rw ] && [ $(( $1 & 0x2000 )) != 0 ]; then
        python3 -I - "$DEV" "$base" <<'EOF' || fail "$name: journal not off"
import struct, sys
path, base = sys.argv[1], int(sys.argv[2])
img = open(path, "rb").read()
for at in (base + 1024, base + 65536 - 1024):
    attr, jib = struct.unpack_from(">II", img, at + 4)
    assert attr & 0x2000 == 0, (at, hex(attr))
    assert jib == 0, (at, jib)
EOF
    fi
}

clean=0x100 journaled=0x2100
expect plain-clean       rw     $clean     0x1 none 0 0
expect plain-highbit     rw     0x80000100 0x1 none 0 0
expect journal-needinit  rw     $journaled 0x5 none 0 0
expect journal-empty-le  rw     $journaled 0x1 le 4096 4096
expect journal-empty-be  rw     $journaled 0x1 be 512 512
expect journal-entries   rw     $journaled 0x1 le 4096 12288
expect journal-external  rw     $journaled 0x3 le 0 0
expect journal-garbage   rw     $journaled 0x1 none 0 0
expect dirty             "ro: the volume was not unmounted" 0x0 0x1 none 0 0
expect inconsistent      "ro: the volume is marked" 0x900 0x1 none 0 0
expect software-locked   "ro: the volume is locked" 0x8100 0x1 none 0 0
expect hardware-locked   "ro: the volume is locked" 0x180 0x1 none 0 0

# A guest can leave the inconsistent bit set along with the cleanly-unmounted
# bit. fsck reports the volume OK but keeps that mark, so hfs_ready clears it
# with hfs_clear_stale_inconsistent. It must refuse a dirty, locked or clean
# header, and clear both volume headers when the volume is cleanly unmounted.
check_stale() {
    name=$1 want_rc=$2 want_attr=$3
    shift 3
    make "$tmp/$name.img" "$@"
    DEV=$tmp/$name.img
    if hfs_clear_stale_inconsistent "$DEV" "$base"; then got_rc=0; else got_rc=1; fi
    [ "$got_rc" = "$want_rc" ] || fail "$name: stale-clear rc $got_rc, wanted $want_rc"
    python3 -I - "$DEV" "$base" "$want_attr" <<'EOF' || fail "$name: stale-clear changed the attributes"
import struct, sys
path, base, want = sys.argv[1], int(sys.argv[2]), int(sys.argv[3], 0)
img = open(path, "rb").read()
for at in (base + 1024, base + 65536 - 1024):
    attr = struct.unpack_from(">I", img, at + 4)[0]
    assert attr == want, (hex(at), hex(attr), hex(want))
EOF
    echo "ok: $name stale-clear rc=$got_rc attr=$want_attr"
}
check_stale stale-inconsistent 0 0x100 0x900 0x1 none 0 0
check_stale stale-dirty         1 0x800 0x800 0x1 none 0 0
check_stale stale-locked        1 0x8900 0x8900 0x1 none 0 0
check_stale stale-clean         1 0x100 0x100 0x1 none 0 0
# do_mount releases the MTP share before it mounts the folder it was asked for.
# A shell function shares its variables with its caller, so do_umount must not
# set any do_mount uses: when it took over "dir" the card was mounted back at
# the share, and RepriseOS's extensions were written to a folder in memory
# while the tool reported success (2026-12-22; first-install-rig.sh shows it).
used=$(sed -n '/^do_mount()/,/^}/p' "$poc/iridium-vpod" | grep -oE '\$\{?[a-z_]+' | tr -d '${' | sort -u)
for v in $(sed -n '/^do_umount()/,/^}/p' "$poc/iridium-vpod" | grep -v '^ *#' | grep -oE '(^|[ ;])([a-z_]+)=|for [a-z_]+ in' | sed -E 's/^[ ;]*//; s/^for //; s/(=| in)$//' | sort -u); do
    ! printf '%s\n' "$used" | grep -qx "$v" || fail "do_umount sets $v, which do_mount still needs"
done

echo "test-hfs-write-mode: ok"
