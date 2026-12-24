#!/bin/sh
# Checks the headless frame reader and the blank-frame gate.
#
# Builds known PPM frames, then feeds the same format the runner publishes on
# frames.fifo through a real FIFO. A reader that accepts a blank screen or a
# truncated frame would let a dead guest pass the UI test, so both are forced
# to fail here.
#
# Usage: sh firmware/poc/tests/test-frame-capture.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
tool="$root/tools/frame-capture"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }

python3 - "$tmp" <<'PY'
import sys
from pathlib import Path

root = Path(sys.argv[1])

def ppm(path, shift):
    w, h = 320, 240
    px = bytearray(w * h * 3)
    for y in range(h):
        for x in range(w):
            i = 3 * (y * w + x)
            px[i] = (x + shift) % 256
            px[i + 1] = (y * 2 + shift) % 256
            px[i + 2] = ((x ^ y) + shift) % 256
    path.write_bytes(f"P6\n{w} {h}\n255\n".encode() + px)

def blank(path, colour):
    w, h = 320, 240
    path.write_bytes(f"P6\n{w} {h}\n255\n".encode() + bytes(colour) * (w * h * 3))

(root / "good").mkdir()
for n in range(5):
    ppm(root / "good" / f"frame-{n:04d}.ppm", n * 13)
(root / "blank").mkdir()
for n in range(3):
    blank(root / "blank" / f"frame-{n:04d}.ppm", (255, 255, 255))
PY

# ---- a picture with content passes ---------------------------------------
"$tool" check "$tmp/good" --json "$tmp/good.json" > "$tmp/good.out" \
    || fail "a gradient frame was rejected"
grep -q "5 PPM frames" "$tmp/good.out" || fail "the check did not count five frames"
python3 - "$tmp/good.json" <<'PY' || fail "the check summary is wrong"
import json, sys
d = json.load(open(sys.argv[1]))
assert d["frames"] == 5, d
assert d["min_colours"] > 8, d
PY

# ---- one flat screen fails ------------------------------------------------
set +e
"$tool" check "$tmp/blank" > "$tmp/blank.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "a blank directory exited $rc, expected 1"
grep -q "blank" "$tmp/blank.out" || fail "the blank refusal has no reason"

# ---- the FIFO protocol, including an event and measured timing -----------
mkfifo "$tmp/frames.fifo"
python3 - "$tmp/frames.fifo" <<'PY' &
import os, struct, sys, time
fifo = sys.argv[1]
w, h = 320, 240
fd = os.open(fifo, os.O_WRONLY)
event = struct.pack("<IH2xI4x", 0x31455049, 2, 1234)
os.write(fd, event)
for seq in range(1, 9):
    pixels = bytearray(w * h * 2)
    for y in range(h):
        for x in range(w):
            v = ((x + seq * 9) & 0x1f) << 11 | ((y + seq * 7) & 0x3f) << 5 | ((x ^ y) & 0x1f)
            pixels[2 * (y * w + x)] = v & 0xff
            pixels[2 * (y * w + x) + 1] = v >> 8
    os.write(fd, struct.pack("<IHHI4x", 0x31465049, w, h, seq) + pixels)
    time.sleep(0.02)
os.close(fd)
PY
writer=$!
"$tool" read "$tmp/frames.fifo" --frames 8 --timeout 5 \
    --out "$tmp/captured" --json "$tmp/stream.json" > "$tmp/stream.out" \
    || fail "the FIFO reader failed"
wait "$writer"
grep -q "event 2 = 1234" "$tmp/stream.out" || fail "the event was not reported"
grep -q "8 frames" "$tmp/stream.out" || fail "the reader did not count eight frames"
[ -f "$tmp/captured/frame-0001.ppm" ] || fail "the first frame was not written"
"$tool" check "$tmp/captured" > /dev/null || fail "a captured frame did not pass the check"
python3 - "$tmp/stream.json" <<'PY' || fail "the stream summary is wrong"
import json, sys
d = json.load(open(sys.argv[1]))
assert d["frames"] == 8, d
assert d["fps"] > 10, d
assert d["p95_ms"] > 0, d
PY

# ---- a stream that stops short of the requested count is a failure ------
mkfifo "$tmp/short.fifo"
python3 - "$tmp/short.fifo" <<'PY' &
import os, struct, sys
fd = os.open(sys.argv[1], os.O_WRONLY)
w, h = 320, 240
pixels = bytearray(w * h * 2)
for i in range(w * h):
    v = ((i * 37) & 0x1f) << 11 | ((i * 11) & 0x3f) << 5 | (i & 0x1f)
    pixels[2 * i] = v & 0xff
    pixels[2 * i + 1] = v >> 8
os.write(fd, struct.pack("<IHHI4x", 0x31465049, w, h, 1) + pixels)
os.close(fd)
PY
writer=$!
set +e
"$tool" read "$tmp/short.fifo" --frames 5 --timeout 2 > "$tmp/short.out" 2>&1
rc=$?
set -e
wait "$writer"
[ "$rc" = 1 ] || fail "a one-frame stream exited $rc for a five-frame request, expected 1"
grep -q "ended after 1 frames, expected 5" "$tmp/short.out" \
    || fail "the short-stream refusal does not name the count"

# ---- a truncated frame is a failure, not a short success -----------------
mkfifo "$tmp/truncated.fifo"
python3 - "$tmp/truncated.fifo" <<'PY' &
import os, struct, sys
fd = os.open(sys.argv[1], os.O_WRONLY)
os.write(fd, struct.pack("<IHHI4x", 0x31465049, 320, 240, 1) + b"\0" * 100)
os.close(fd)
PY
writer=$!
set +e
"$tool" read "$tmp/truncated.fifo" --frames 1 --timeout 2 > "$tmp/trunc.out" 2>&1
rc=$?
set -e
wait "$writer" || true
[ "$rc" = 1 ] || fail "a truncated frame exited $rc, expected 1"
grep -q "truncated" "$tmp/trunc.out" || fail "the truncation refusal has no reason"

# ---- a pipe the writer creates later is awaited, not a hard error --------
python3 - "$tmp/later.fifo" <<'PY' &
import os, struct, sys, time
path = sys.argv[1]
time.sleep(0.4)                         # the reader starts first
os.mkfifo(path, 0o666)
fd = os.open(path, os.O_WRONLY)
w, h = 320, 240
pixels = bytearray(w * h * 2)
for i in range(w * h):
    v = ((i * 37) & 0x1f) << 11 | ((i * 11) & 0x3f) << 5 | (i & 0x1f)
    pixels[2 * i] = v & 0xff
    pixels[2 * i + 1] = v >> 8
os.write(fd, struct.pack("<IHHI4x", 0x31465049, w, h, 1) + pixels)
os.close(fd)
PY
writer=$!
"$tool" read "$tmp/later.fifo" --frames 1 --timeout 5 \
    > "$tmp/later.out" 2>&1 || fail "a pipe created by its writer was not awaited"
wait "$writer"
grep -q "1 frames" "$tmp/later.out" || fail "the late pipe delivered no frame"

# ---- no writer is a timeout, not an empty success ------------------------
mkfifo "$tmp/idle.fifo"
set +e
"$tool" read "$tmp/idle.fifo" --frames 1 --timeout 0.5 > "$tmp/idle.out" 2>&1
rc=$?
set -e
[ "$rc" = 1 ] || fail "an idle FIFO exited $rc, expected 1"
grep -q -E "no writer|no frame arrived|stream ended after 0 frames" "$tmp/idle.out" \
    || fail "the idle refusal has no reason"

echo "test-frame-capture: all checks passed"
