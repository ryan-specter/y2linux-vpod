#!/bin/sh
# Host test for tools/y2-colourways and firmware/poc/iridium-colourway.
# Uses a synthetic transparent PNG (no third-party art); checks the ICO and
# ICNS headers, catalog and the helper's conflict rules.
set -eu
root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-y2-colourways.XXXXXX")
trap 'rm -rf "$tmp"' EXIT INT TERM
fail() { echo "FAIL: $*" >&2; exit 1; }

mkdir -p "$tmp/assets" "$tmp/state" "$tmp/vol"
python3 - "$tmp/assets/black.png" "$tmp/assets/blue.png" <<'PY'
import struct, sys, zlib

def png(path, rgb):
    w = h = 512
    raw = bytearray()
    for y in range(h):
        raw.append(0)
        for x in range(w):
            inside = 80 < x < w - 80 and 40 < y < h - 40
            raw.extend((*rgb, 255 if inside else 0))
    def chunk(kind, body):
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body) & 0xffffffff)
    ihdr = struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0)
    data = b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", ihdr) + chunk(b"IDAT", zlib.compress(bytes(raw), 6)) + chunk(b"IEND", b"")
    open(path, "wb").write(data)

png(sys.argv[1], (20, 20, 20))
png(sys.argv[2], (30, 80, 200))
PY
printf 'black\tBlack\nblue\tBlue\n' > "$tmp/assets/labels.tsv"
printf 'black\t#141414\nblue\t#1e50c8\n' > "$tmp/assets/accents.tsv"

"$root/tools/y2-colourways" "$tmp/assets" >/dev/null
[ -f "$tmp/assets/catalog.tsv" ] || fail "no catalog"
[ "$(wc -l < "$tmp/assets/catalog.tsv" | tr -d ' ')" = 3 ] || fail "catalog rows"
grep -q "$(printf '^blue\tBlue\tblue.png\tblue.ico\tblue.icns\t#1e50c8$')" "$tmp/assets/catalog.tsv" || fail "catalog row"
python3 - "$tmp/assets" <<'PY'
import struct, sys
from pathlib import Path
d = Path(sys.argv[1])
for name in ("black", "blue"):
    ico = (d / f"{name}.ico").read_bytes()
    reserved, kind, count = struct.unpack("<HHH", ico[:6])
    assert (reserved, kind, count) == (0, 1, 6), (reserved, kind, count)
    sizes = []
    for i in range(count):
        w, h, colors, res, planes, bpp, n, off = struct.unpack("<BBBBHHII", ico[6 + i * 16:22 + i * 16])
        size = 256 if w == 0 else w
        sizes.append(size)
        assert bpp == 32 and off + n <= len(ico)
        blob = ico[off:off + n]
        if size >= 64:
            assert blob[:8] == b"\x89PNG\r\n\x1a\n", "large icon not PNG"
        else:
            assert struct.unpack("<I", blob[:4])[0] == 40, "small icon not DIB"
    assert sizes == [16, 32, 48, 64, 128, 256], sizes
    icns = (d / f"{name}.icns").read_bytes()
    assert icns[:4] == b"icns" and struct.unpack(">I", icns[4:8])[0] == len(icns)
    pos = 8
    kinds = []
    while pos < len(icns):
        t = icns[pos:pos + 4].decode("ascii")
        n = struct.unpack(">I", icns[pos + 4:pos + 8])[0]
        assert icns[pos + 8:pos + 16] == b"\x89PNG\r\n\x1a\n", t
        kinds.append(t)
        pos += n
    assert pos == len(icns) and "ic10" in kinds and "icp4" in kinds, kinds
    assert (d / f"{name}.bin").stat().st_size == 160 * 160 * 2
PY

helper="$root/firmware/poc/iridium-colourway"
export IRIDIUM_Y2_COLOUR_DIR="$tmp/state" IRIDIUM_Y2_ICONS="$tmp/assets" IRIDIUM_VPOD_ROOT="$tmp/vol"
# helper looks in $ICONS/<name>/Y2.ico; mirror the tool output there
for c in black blue; do
    mkdir -p "$tmp/assets/$c"
    cp "$tmp/assets/$c.ico" "$tmp/assets/$c/Y2.ico"
    cp "$tmp/assets/$c.icns" "$tmp/assets/$c/Y2.icns"
done
"$helper" list | grep -q "^blue	Blue	0$" || fail "list row"
"$helper" set blue >/dev/null
[ "$("$helper" get | head -n1)" = blue ] || fail "get selected"
"$helper" apply >/dev/null
cmp -s "$tmp/vol/Y2.ico" "$tmp/assets/blue/Y2.ico" || fail "blue ico not applied"
cmp -s "$tmp/vol/.VolumeIcon.icns" "$tmp/assets/blue/Y2.icns" || fail "blue icns not applied"
grep -q '^icon=Y2.ico$' "$tmp/vol/autorun.inf" || fail "autorun missing"
# another of our icons replaces the old one
"$helper" set black >/dev/null
"$helper" apply >/dev/null
cmp -s "$tmp/vol/Y2.ico" "$tmp/assets/black/Y2.ico" || fail "colour change did not update icon"
# owner files are never replaced
printf 'owner icon' > "$tmp/vol/Y2.ico"
printf 'owner autorun' > "$tmp/vol/autorun.inf"
"$helper" clear >/dev/null
[ "$(cat "$tmp/vol/Y2.ico")" = "owner icon" ] || fail "clear removed owner ico"
[ "$(cat "$tmp/vol/autorun.inf")" = "owner autorun" ] || fail "clear removed owner autorun"
[ ! -e "$tmp/vol/.VolumeIcon.icns" ] || fail "clear kept our icns"
out=$("$helper" apply)
printf '%s\n' "$out" | grep -q "^kept	Y2.ico$" || fail "owner ico kept line"
printf '%s\n' "$out" | grep -q "^kept	autorun.inf$" || fail "owner autorun kept line"
[ "$(cat "$tmp/vol/Y2.ico")" = "owner icon" ] || fail "owner ico overwritten"
[ "$(cat "$tmp/vol/autorun.inf")" = "owner autorun" ] || fail "owner autorun overwritten"
echo "PASS: y2 colourways tool and helper"
