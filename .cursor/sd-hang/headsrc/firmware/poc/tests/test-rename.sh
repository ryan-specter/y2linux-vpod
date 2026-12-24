#!/bin/sh
# test-rename: a rename must update both master-playlist copies in iTunesDB.
# Finder shows the device name from the type-3 playlist dataset while the
# guest reads the type-2 one; changing only one makes them disagree.
#
# Usage: sh firmware/poc/tests/test-rename.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library" "$here/../podium-library.c" \
    || fail "builder did not compile"

python3 - "$tmp" <<'PY'
import os, struct, sys
root = sys.argv[1]

def mhod(title):
    u = title.encode("utf-16le")
    n = 0x28 + len(u)
    h = bytearray(n)
    h[:4] = b"mhod"
    struct.pack_into("<I", h, 4, 0x18)
    struct.pack_into("<I", h, 8, n)
    struct.pack_into("<I", h, 0xc, 1)       # title
    struct.pack_into("<I", h, 0x18, 1)
    struct.pack_into("<I", h, 0x1c, len(u))    # bytes, not code units
    struct.pack_into("<I", h, 0x20, 1)
    h[0x28:] = u
    return h

def mhyp(title):
    body = bytes(mhod(title))
    n = 0x6c + len(body)
    h = bytearray(n)
    h[:4] = b"mhyp"
    struct.pack_into("<I", h, 4, 0x6c)
    struct.pack_into("<I", h, 8, n)
    h[0x6c:] = body
    return h

def mhsd(ds_type, title):
    pl = mhyp(title)
    mhlp = bytearray(0x5c) + pl
    mhlp[:4] = b"mhlp"
    struct.pack_into("<I", mhlp, 4, 0x5c)
    struct.pack_into("<I", mhlp, 8, 1)       # one playlist
    h = bytearray(0x60) + mhlp
    h[:4] = b"mhsd"
    struct.pack_into("<I", h, 4, 0x60)
    struct.pack_into("<I", h, 8, len(h))
    struct.pack_into("<I", h, 0xc, ds_type)
    return h

# Finder showed "Old Finder" from type 3 while the guest had "Old Guest" in
# type 2, reproducing the mismatch fixed above.
children = bytes(mhsd(3, "Old Finder")) + bytes(mhsd(2, "Old Guest"))
hdr = bytearray(0x6c)
hdr[:4] = b"mhbd"
struct.pack_into("<I", hdr, 4, 0x6c)
struct.pack_into("<I", hdr, 8, 0x6c + len(children))
struct.pack_into("<I", hdr, 0x10, 0x0d)
struct.pack_into("<I", hdr, 0x14, 2)
os.makedirs(os.path.join(root, "disk", "iPod_Control", "iTunes"))
open(os.path.join(root, "disk", "iPod_Control", "iTunes", "iTunesDB"), "wb").write(hdr + children)
PY

"$tmp/podium-library" --name "$tmp/disk" "Ryan's Y2" >/dev/null || fail "rename failed"
[ "$("$tmp/podium-library" --name "$tmp/disk")" = "Ryan's Y2" ] || fail "read-back name wrong"
python3 - "$tmp/disk/iPod_Control/iTunes/iTunesDB" <<'PY'
import struct, sys
b = open(sys.argv[1], "rb").read()
assert b[:4] == b"mhbd" and struct.unpack_from("<I", b, 8)[0] == len(b), "bad header length"
titles = []
pos = struct.unpack_from("<I", b, 4)[0]
for _ in range(struct.unpack_from("<I", b, 0x14)[0]):
    assert b[pos:pos+4] == b"mhsd", "bad mhsd"
    sz = struct.unpack_from("<I", b, pos + 8)[0]
    ds_type = struct.unpack_from("<I", b, pos + 0xc)[0]
    p = pos + struct.unpack_from("<I", b, pos + 4)[0]
    q = p + struct.unpack_from("<I", b, p + 4)[0]
    r = q + struct.unpack_from("<I", b, q + 4)[0]
    n = struct.unpack_from("<I", b, r + 0x1c)[0]
    titles.append((ds_type, b[r+0x28:r+0x28+n].decode("utf-16le")))
    pos += sz
assert titles == [(3, "Ryan's Y2"), (2, "Ryan's Y2")], titles
PY
[ -f "$tmp/disk/iPod_Control/iTunes/vpod-name" ] || fail "fallback name file missing"
echo "test-rename: ok"
