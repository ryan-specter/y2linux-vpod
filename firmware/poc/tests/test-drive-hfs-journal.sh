#!/bin/sh
# podium-drive mount rw on HFS+ turns a clean journal off, the same header
# writes as iridium-vpod, and refuses a dirty volume.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

awk '/^(be32_at|be32_put|hfs_journal_off)\(\) \{/{p=1} p{print} p&&/^\}/{p=0}' \
    "$poc/podium-drive" > "$tmp/lib.sh"
grep -q '^hfs_journal_off()' "$tmp/lib.sh" || fail "hfs_journal_off missing"
. "$tmp/lib.sh"

base=1048576
make() {
    python3 -I - "$1" "$2" "$base" <<'PY'
import struct, sys
path, attr, base = sys.argv[1], int(sys.argv[2], 0), int(sys.argv[3])
img = bytearray(base + 65536)
vh = base + 1024
img[vh:vh + 4] = b"H+\x00\x04"
struct.pack_into(">I", img, vh + 4, attr)
struct.pack_into(">I", img, vh + 12, 2)
struct.pack_into(">I", img, vh + 40, 4096)
struct.pack_into(">I", img, vh + 44, 16)
img[base + 65536 - 1024:base + 65536 - 512] = img[vh:vh + 512]
open(path, "wb").write(img)
PY
}

journal_off() {
    python3 -I - "$1" "$base" <<'PY'
import struct, sys
path, base = sys.argv[1], int(sys.argv[2])
img = open(path, "rb").read()
for at in (base + 1024, base + 65536 - 1024):
    attr, jib = struct.unpack_from(">II", img, at + 4)
    assert attr & 0x2000 == 0, (hex(at), hex(attr))
    assert jib == 0, (hex(at), jib)
PY
}

make "$tmp/plain.img" 0x100
hfs_journal_off "$tmp/plain.img" "$base" || fail "clean non-journaled refused"

make "$tmp/j.img" 0x2100
hfs_journal_off "$tmp/j.img" "$base" || fail "clean journaled refused"
journal_off "$tmp/j.img" || fail "journal still on"

make "$tmp/dirty.img" 0x2000
if hfs_journal_off "$tmp/dirty.img" "$base"; then
    fail "dirty volume accepted"
fi
python3 -I - "$tmp/dirty.img" "$base" <<'PY' || fail "dirty volume was rewritten"
import struct, sys
path, base = sys.argv[1], int(sys.argv[2])
img = open(path, "rb").read()
attr = struct.unpack_from(">I", img, base + 1024 + 4)[0]
assert attr == 0x2000, hex(attr)
PY

echo "test-drive-hfs-journal: PASS"
