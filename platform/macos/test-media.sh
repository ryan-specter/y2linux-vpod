#!/bin/sh
# test-media.sh: media integration checks for the macOS host
# (docs/MEDIA-INTEGRATION.md). Part 1 runs the pure logic (NowPlaying.swift):
# guest volume mapping, closed-loop stepping, media-key routing and the Now
# Playing model. Part 2 builds a synthetic folder drive with an iTunesDB and an
# ArtworkDB + ithmb and checks vpod-media-ctl reads metadata and artwork without
# modifying the drive. No guest, no MediaPlayer, no network.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d /tmp/vpod-media-test.XXXXXX)
trap 'rm -rf "$tmp"' EXIT

echo "  logic:"
cp "$here/test-media.swift" "$tmp/main.swift"
swiftc -suppress-warnings -swift-version 5 -framework Foundation \
    "$here/Sources/VpodMac/NowPlaying.swift" "$tmp/main.swift" -o "$tmp/test-media"
"$tmp/test-media"

echo "  metadata helper:"
python3 - "$tmp" <<'PY'
import struct, sys
from pathlib import Path
tmp = Path(sys.argv[1])
drive = tmp / "drive"
(drive / "iPod_Control/iTunes").mkdir(parents=True)
(drive / "iPod_Control/Artwork").mkdir(parents=True)

def u32(v): return struct.pack("<I", v)
def u16(v): return struct.pack("<H", v)
def rec(tag, hdr, body):
    return tag + u32(hdr) + u32(12 + len(body)) + body
def mhod_str(kind, text):
    raw = text.encode("utf-16le")
    return rec(b"mhod", 0x18, u32(kind) + u32(0) * 2 + u32(1) + u32(len(raw)) + u32(1) + u32(0) + raw)
def mhit(tid, dbid, title, artist, album, loc, ms, pic_id):
    body = bytearray(0x270 - 12)
    struct.pack_into("<I", body, 0x00, 4)
    struct.pack_into("<I", body, 0x04, tid)
    struct.pack_into("<I", body, 0x1c, ms)
    struct.pack_into("<I", body, 0x20, 3)
    struct.pack_into("<Q", body, 0x64, dbid)
    struct.pack_into("<I", body, 0x154, pic_id)
    struct.pack_into("<I", body, 0xc4, 1)
    strings = mhod_str(1, title) + mhod_str(2, loc) + mhod_str(3, album) + mhod_str(4, artist)
    return rec(b"mhit", 0x270, bytes(body) + strings)
t1 = mhit(100, 0x1111, "Midnight Drive", "vPod Acoustic", "Classic Sessions",
          ":iPod_Control:Music:F08:VPABC.mp3", 215000, 5)
t2 = mhit(101, 0x2222, "Second Song", "Someone", "Other",
          ":iPod_Control:Music:F08:VPDEF.mp3", 180000, 0)
mhlt = b"mhlt" + u32(0x5c) + u32(2) + b"\0" * (0x5c - 12) + t1 + t2
mhsd = rec(b"mhsd", 0x60, u32(1) + b"\0" * (0x60 - 16) + mhlt)
db = rec(b"mhbd", 0x68, u32(1) + u32(0x0d) + u32(2) + struct.pack("<Q", 0x5eed) + u16(2) +
         b"\0" * (0x68 - 12 - 22) + mhsd)
(drive / "iPod_Control/iTunes/iTunesDB").write_bytes(db)

W = H = 320
pix = bytearray()
for y in range(H):
    for x in range(W):
        pix += u16((((x * 31) // W) << 11) | (((y * 63) // H) << 5) | 15)
(drive / "iPod_Control/Artwork/F1060_1.ithmb").write_bytes(bytes(pix))
def mhod_pic(fmt, off, nbytes, w, h, fname):
    im = rec(b"mhni", 76, u32(1) + u32(fmt) + u32(off) + u32(nbytes) + u32(0) +
             u16(w) + u16(h) + u32(0) + u32(nbytes))
    raw = fname.encode("utf-16le")
    st = rec(b"mhod", 0x18, u32(3) + u32(0) * 2 + u32(len(raw)) + u32(2) + u32(0) + raw)
    return rec(b"mhod", 0x18, u32(2) + u32(0) * 2 + im + st)
child = mhod_pic(1060, 0, W * H * 2, W, H, ":F1060_1.ithmb")
mhii_body = bytearray(152 - 12)
struct.pack_into("<I", mhii_body, 0, 1)
struct.pack_into("<I", mhii_body, 4, 5)
struct.pack_into("<Q", mhii_body, 8, 0x1111)
mhii = rec(b"mhii", 152, bytes(mhii_body) + child)
mhli = b"mhli" + u32(0x5c) + u32(1) + b"\0" * (0x5c - 12) + mhii
sd1 = rec(b"mhsd", 96, u32(1) + b"\0" * (96 - 16) + mhli)
artdb = rec(b"mhfd", 132, u32(0) + u32(6) + u32(3) + u32(0) + u32(100) + b"\0" * 16 + u32(6) +
            b"\0" * (132 - 12 - 40) + sd1)
(drive / "iPod_Control/Artwork/ArtworkDB").write_bytes(artdb)
(tmp / "nowplaying").write_text("iPod_Control/Music/F08/VPABC.mp3\n1\n")
PY

python3 - "$here" "$tmp" <<'PY'
import hashlib, json, subprocess, sys
from pathlib import Path
here, tmp = Path(sys.argv[1]), Path(sys.argv[2])
drive = tmp / "drive"
ctl = str(here / "vpod-media-ctl")
db = drive / "iPod_Control/iTunes/iTunesDB"
art = drive / "iPod_Control/Artwork/ArtworkDB"
before = (hashlib.sha256(db.read_bytes()).hexdigest(), hashlib.sha256(art.read_bytes()).hexdigest())

r = subprocess.run([sys.executable, ctl, "track", str(drive),
                    "iPod_Control/Music/F08/VPABC.mp3", "--artwork-out", str(tmp / "cover.png")],
                   capture_output=True, text=True)
assert r.returncode == 0, r.stderr
m = json.loads(r.stdout)
assert m["ok"] is True, m
assert m["title"] == "Midnight Drive" and m["artist"] == "vPod Acoustic", m
assert m["album"] == "Classic Sessions" and m["duration_ms"] == 215000, m
assert m["artwork"].endswith("cover.png"), m
png = (tmp / "cover.png").read_bytes()
assert png[:8] == b"\x89PNG\r\n\x1a\n" and png[16:24] == b"\x00\x00\x01\x40\x00\x00\x01\x40", "320x320 PNG"
print("ok   track metadata and 320x320 artwork from the drive's own database")

r = subprocess.run([sys.executable, ctl, "nowplaying", str(tmp), str(drive)],
                   capture_output=True, text=True)
n = json.loads(r.stdout)
assert n["ok"] and n["title"] == "Midnight Drive" and n["serial"] == 1, n
print("ok   nowplaying reads the runner's track path and resolves it")

r = subprocess.run([sys.executable, ctl, "track", str(drive), "iPod_Control/Music/F08/NOPE.mp3"],
                   capture_output=True, text=True)
assert json.loads(r.stdout)["ok"] is False, r.stdout
print("ok   an unknown track is not-ok, never a guess")

(tmp / "nowplaying").write_text("")
r = subprocess.run([sys.executable, ctl, "nowplaying", str(tmp), str(drive)], capture_output=True, text=True)
assert json.loads(r.stdout)["ok"] is False, r.stdout
print("ok   an empty nowplaying file is not-ok")

after = (hashlib.sha256(db.read_bytes()).hexdigest(), hashlib.sha256(art.read_bytes()).hexdigest())
assert before == after, "the helper must never modify iTunesDB or ArtworkDB"
print("ok   iTunesDB and ArtworkDB are byte-identical after the lookups (read-only)")
PY

echo "test-media: PASS"
