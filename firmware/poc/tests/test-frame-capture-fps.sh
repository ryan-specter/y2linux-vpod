#!/bin/sh
# test-frame-capture-fps: the frame reader must not report a rate for a stream
# that carried one frame.
#
# A one-frame capture has no interval, so `fps` is undefined. The reader used
# to print 0.0 there, and a report of "1 frames, 0.0 fps" from the production
# Classic machine was read twice as "the machine presents at zero frames per
# second" when it only meant the capture asked for one frame. This checks the
# reader's own arithmetic on a synthetic pipe, without booting a guest:
#
#   one frame  -> "fps n/a (one frame)", JSON fps null, exit 0
#   two frames -> a finite positive fps, JSON fps a number, exit 0
set -eu

root=$(cd "$(dirname "$0")/../../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT INT TERM

# One 320x240 frame body, RGB565, with enough distinct values to pass the
# colour floor. The reader only counts distinct pixels, so a ramp is enough.
frame() {
    python3 - "$1" "$2" <<'PY'
import struct, sys
seq = int(sys.argv[2])
w, h = 320, 240
hdr = struct.pack("<IHHI", 0x31465049, w, h, seq) + b"\0" * 4
body = bytearray()
for i in range(w * h):
    v = (i * 7 + seq) & 0xFFFF
    body += struct.pack("<H", v)
sys.stdout.buffer.write(hdr + bytes(body))
PY
}

write_stream() {   # $1 = fifo, $2 = frame count
    python3 - "$1" "$2" <<'PY'
import os, sys, struct
fifo, n = sys.argv[1], int(sys.argv[2])
w, h = 320, 240
body = bytearray()
for i in range(w * h):
    body += struct.pack("<H", i & 0xFFFF)
fd = os.open(fifo, os.O_WRONLY)          # blocks until the reader opens
with os.fdopen(fd, "wb") as f:
    for seq in range(1, n + 1):
        f.write(struct.pack("<IHHI", 0x31465049, w, h, seq) + b"\0" * 4)
        f.write(bytes(body))
PY
}

check() {          # $1 = frame count, $2 = expected phrase
    fifo="$tmp/f$1.fifo"
    rm -f "$fifo"
    mkfifo "$fifo"
    ( write_stream "$fifo" "$1" ) &
    writer=$!
    "$root/tools/frame-capture" read "$fifo" --frames "$1" --timeout 10 \
        --min-colors 1 --json "$tmp/$1.json" >"$tmp/$1.out" 2>&1 || {
        cat "$tmp/$1.out"; echo "FAIL: $1 frame(s): the reader exited non-zero"; exit 1; }
    wait "$writer" 2>/dev/null || true
    if ! grep -q "$2" "$tmp/$1.out"; then
        cat "$tmp/$1.out"
        echo "FAIL: $1 frame(s): expected \"$2\" in the report"
        exit 1
    fi
}

check 1 "fps n/a (one frame)"
check 2 " fps,"

# The JSON says the same thing the text does, so a consumer reading the file
# cannot turn a single frame into a rate either.
python3 - "$tmp/1.json" "$tmp/2.json" <<'PY' || exit 1
import json, sys
one = json.load(open(sys.argv[1]))
two = json.load(open(sys.argv[2]))
assert one["frames"] == 1 and one["fps"] is None, one
assert two["frames"] == 2 and isinstance(two["fps"], float) and two["fps"] > 0, two
print(f"test-frame-capture-fps: one frame -> fps {one['fps']}, "
      f"two frames -> {two['fps']:.1f} fps")
PY

echo "test-frame-capture-fps: PASS"
