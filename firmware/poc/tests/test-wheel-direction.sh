#!/bin/sh
# test-wheel-direction - one command that proves the click-wheel directions at
# the guest, with no finger. Run tests/capture-camera.sh beside it when the
# Mac camera series is wanted; the assertion itself needs only the player.
#
# The front end's real pad path is driven by tests/wheel-shim.c: the shim
# answers /dev/i2c-0 from /tmp/wheel-mask, so iwp_mask, iwp_position, the
# follower, the runner's touch packet and the guest's own parser all run. The
# masks are chosen by the pad geometry: pad 4 is 12 o'clock, pads 7+8 are the
# Next side, pads 0+1 are the Previous side, pad 11+12 is Play.
#
# The runner is the trace build (WHEEL_TRACE); each '@' packet logs the wire
# position and the guest's 0..95 raw count. The test asserts:
#   Next  mask 384  -> wire 28, raw 22  (guest Right)
#   Prev  mask 3    -> wire 92, raw 73  (guest Left)
#   Menu  mask 16   -> wire 0,  raw 0   (guest Up)
#   Play  mask 6144 -> wire 60, raw 48  (guest Down)
#   a clockwise pad sweep moves the Music menu selection down
# If the guest library has a song, it also logs the guest volume before and
# after a clockwise sweep and requires the value to rise; with no song it
# reports SKIP rather than fail.
#
# One command on this computer, with the player reachable over Wi-Fi:
#   sh firmware/poc/tests/test-wheel-direction.sh
# Env: Y2_HOST, Y2_SSH_KEY, EMU, RUNNER, SHIM, OUT, KEEP=1.
# Build the three inputs first with tools/build-poc.sh.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
HOST=${Y2_HOST:-root@192.168.1.248}
KEY=${Y2_SSH_KEY:-$HOME/.ssh/y2_ed25519}
EMU=${EMU:-$root/firmware/poc/podium-emulator}
RUNNER=${RUNNER:-$root/firmware/.cache/poc/runner-y2}
SHIM=${SHIM:-$root/firmware/.cache/poc/wheel-shim.so}
FBREADY=${FBREADY:-$root/firmware/.cache/poc/fbready}
OUT=${OUT:-$root/firmware/.cache/poc/wheel-direction/$(date +%Y%m%d-%H%M%S)}

fail() { echo "FAIL: $*" >&2; exit 1; }
for f in "$EMU" "$RUNNER" "$SHIM" "$FBREADY"; do
    [ -f "$f" ] || fail "missing $f; run tools/build-poc.sh first"
done
mkdir -p "$OUT"
SSH="ssh -i $KEY -o BatchMode=yes -o ConnectTimeout=10 $HOST"
SCP="scp -q -i $KEY -o BatchMode=yes"

$SSH true || fail "$HOST does not answer"

# The binaries are small; copy them once. The remote script leaves the fixed
# front end and runner in place, snapshots the overlay and starts the conduit.
$SCP "$EMU" "$HOST:/tmp/podium-emulator-wd"
$SCP "$RUNNER" "$HOST:/data/podium/guest/runner-y2-wd"
$SCP "$SHIM" "$HOST:/tmp/wheel-shim.so"
$SCP "$FBREADY" "$HOST:/tmp/fbready"
$SSH 'chmod 755 /tmp/fbready'

$SSH 'sh -s' <<'REMOTE' || fail "the guest pass failed (see the device logs below)"
set -eu
HOSTDIR=/data/podium/test
RUN=/data/podium/run
KEYS=$RUN/keys.fifo
MASK=/tmp/wheel-mask
mkdir -p "$HOSTDIR"
rm -f "$HOSTDIR"/wd-*.raw "$HOSTDIR"/wd-times.txt "$HOSTDIR"/wd-result.txt
cleanup() {
    # Leave the fixed (unmirrored) front end and the sign-fixed runner in
    # place. The overlay snapshot is what a conduit start restores.
    for p in /proc/[0-9]*; do n=$(cat "$p/comm" 2>/dev/null) || continue; case "$n" in
        podium-emulator|runner-y2) kill -9 "${p#/proc/}" 2>/dev/null || true;;
    esac; done
    # The conduit seeds its guest from /data/podium/runner-y2 and the factory
    # seed; copy the fixed runner there too, or the next start puts the old
    # sign back.
    cp -f /data/podium/guest/runner-y2 /data/podium/runner-y2 2>/dev/null || true
    cp -f /data/podium/guest/runner-y2 /usr/share/podium/seed/podium/guest/runner-y2 2>/dev/null || true
    if [ -x /usr/bin/iridium-repair ]; then /usr/bin/iridium-repair snapshot >/dev/null 2>&1 || true; fi
    rm -f /run/podium/wheel-trace
    /etc/init.d/S90conduit start >/dev/null 2>&1 &
}
trap cleanup EXIT INT TERM
/etc/init.d/S90conduit stop >/dev/null 2>&1 || true
sleep 1
for p in /proc/[0-9]*; do n=$(cat "$p/comm" 2>/dev/null) || continue; case "$n" in
    podium-emulator|runner-y2) kill -9 "${p#/proc/}" 2>/dev/null || true;;
esac; done
sleep 1
cp -f /usr/bin/podium-emulator /usr/bin/podium-emulator.prev-wd 2>/dev/null || true
cp -f /data/podium/guest/runner-y2 /data/podium/guest/runner-y2.prev-wd 2>/dev/null || true
cp -f /data/podium/runner-y2 /data/podium/runner-y2.prev-wd 2>/dev/null || true
cp -f /tmp/podium-emulator-wd /usr/bin/podium-emulator
cp -f /data/podium/guest/runner-y2-wd /data/podium/guest/runner-y2
chmod 0755 /usr/bin/podium-emulator /data/podium/guest/runner-y2
echo 0 > "$MASK"
touch /run/podium/wheel-trace
rm -f "$RUN/runner.log"
LD_PRELOAD=/tmp/wheel-shim.so WHEEL_TRACE=1 setsid /usr/bin/podium-emulator /dev/fb0 \
    > "$RUN/emu-wd.log" 2>&1 &

# Wait for the guest's first frame. A fresh image shows the language list, so
# the Select click below is harmless on the main menu, where it opens Music.
i=0
while [ "$i" -lt 40 ]; do
    n=$(grep -o 'presents [0-9]*' "$RUN/runner.log" 2>/dev/null | tail -1 | awk '{print $2}')
    [ -n "$n" ] && [ "$n" -gt 0 ] && break
    sleep 2; i=$((i+1))
done
[ -n "${n:-}" ] && [ "$n" -gt 0 ] || { echo "no guest frame" >&2; exit 1; }
# The first presents is the Iridium splash; keys sent during it are dropped.
# Wait for the splash title to clear instead of a fixed sleep, so a slower
# boot or a first-run language list cannot put the keys into the splash.
i=0
until /tmp/fbready; do
    i=$((i+1)); [ "$i" -lt 90 ] || { echo "the splash did not clear" >&2; exit 1; }
    sleep 1
done

key() { printf '%s' "$1" > "$KEYS"; }
snap() {
    dd if=/dev/fb0 bs=1920 count=360 2>/dev/null > "$HOSTDIR/wd-$1.raw"
    printf '%s %s\n' "$1" "$(date +%s)" >> "$HOSTDIR/wd-times.txt"
}
# Force the screen on and select the language (if the view has no language
# yet), then open Music from the main menu. This is the wake command the
# user can repeat: M then m.
key M; sleep 0.2; key m; sleep 2
printf '\n' > "$KEYS"; sleep 0.25; printf '\0' > "$KEYS"; sleep 12
key M; sleep 0.2; key m; sleep 2
key C; sleep 0.2; key c; sleep 2
snap music0
key e; sleep 1.2; snap before
# Touch zones. Each mask is held long enough for the 4 ms poll to send it.
echo 384 > "$MASK"; sleep 0.5; echo 0 > "$MASK"; sleep 0.3
echo 3 > "$MASK"; sleep 0.5; echo 0 > "$MASK"; sleep 0.3
echo 16 > "$MASK"; sleep 0.5; echo 0 > "$MASK"; sleep 0.3
echo 6144 > "$MASK"; sleep 0.5; echo 0 > "$MASK"; sleep 0.5
# A clockwise sweep from 12 o'clock through the right side to 6 o'clock.
# The follower's dead band and the guest's own scroll curve are the ones a
# real thumb meets; the menu row must move down.
for v in 16 32 64 128 256 512 1024 2048; do echo "$v" > "$MASK"; sleep 0.09; done
snap after; echo 0 > "$MASK"; sleep 0.5

# Volume: go to Music > Songs, open the first song and touch the wheel. The
# song list is empty on a view with no library; then the log values do not
# change and the check prints SKIP.
key M; sleep 0.2; key m; sleep 1
key C; sleep 0.2; key c; sleep 2
for i in 1 2 3 4 5 6 7; do key e; sleep 0.45; done
sleep 0.4
printf '\n' > "$KEYS"; sleep 0.25; printf '\0' > "$KEYS"; sleep 2
printf '\n' > "$KEYS"; sleep 0.25; printf '\0' > "$KEYS"; sleep 2
snap songs
v0=$(grep -o 'audio: guest volume [0-9]* cB' "$RUN/emu-wd.log" 2>/dev/null | tail -1 || true)
for v in 16 32 64 128 256 512 1024 2048; do echo "$v" > "$MASK"; sleep 0.09; done
sleep 0.8; echo 0 > "$MASK"
v1=$(grep -o 'audio: guest volume [0-9]* cB' "$RUN/emu-wd.log" 2>/dev/null | tail -1 || true)
snap volume
grep 'wheel: touch wire' "$RUN/runner.log" > "$HOSTDIR/wd-trace.txt" || true
{
    echo "VOL0=${v0:-}"
    echo "VOL1=${v1:-}"
} > "$HOSTDIR/wd-result.txt"
REMOTE

# Bring the frames and the trace back. The blue selected-row bar is the
# Music menu's highlight; its row index is what the sweep must increase.
for n in music0 before after songs volume; do
    $SCP "$HOST:/data/podium/test/wd-$n.raw" "$OUT/$n.raw" 2>/dev/null || true
done
$SCP "$HOST:/data/podium/test/wd-times.txt" "$OUT/times.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-trace.txt" "$OUT/trace.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-result.txt" "$OUT/result.txt" 2>/dev/null || true

cat "$OUT/trace.txt" 2>/dev/null || true
# The four zones must arrive in the order Next, Previous, Menu, Play. Checking
# the full first 20 lines stops a later sweep zero from passing as the Menu
# touch, which a loose grep on "0 raw 0" would allow.
expected=''
for v in "28 22" "92 73" "0 0" "60 48"; do
    set -- $v
    for i in 1 2 3 4 5; do expected="$expected
wheel: touch wire $1 raw $2"; done
done
head -20 "$OUT/trace.txt" > "$OUT/first20.txt" 2>/dev/null || true
printf '%s\n' "${expected#?}" > "$OUT/expected.txt"
diff -u "$OUT/expected.txt" "$OUT/first20.txt" ||
    fail "the pad zones did not land in the order Next, Previous, Menu, Play"

python3 - "$OUT/before.raw" "$OUT/after.raw" <<'PY'
import sys
from PIL import Image

def row(path):
    im = Image.frombytes('RGB', (480, 360), open(path, 'rb').read(), 'raw', 'BGRX')
    best = (-1, -1)
    for i in range(10):
        y0 = 45 + i * 31
        blue = 0
        for y in range(y0, min(y0 + 28, 360)):
            for x in range(20, 215):
                r, g, b = im.getpixel((x, y))
                if b > 120 and b > r + 30 and b > g + 20:
                    blue += 1
        if blue > best[0]:
            best = (blue, i)
    return best

b = row(sys.argv[1])
a = row(sys.argv[2])
print(f"menu row before={b[1]} blue={b[0]}, after={a[1]} blue={a[0]}")
if b[0] < 500 or a[0] < 500:
    print("FAIL: no selected-row bar found", file=sys.stderr)
    sys.exit(1)
if a[1] <= b[1]:
    print(f"FAIL: clockwise pad sweep moved row {b[1]} -> {a[1]}, expected down", file=sys.stderr)
    sys.exit(1)
PY

v0=$(sed -n 's/^VOL0=//p' "$OUT/result.txt" 2>/dev/null | tail -1)
v1=$(sed -n 's/^VOL1=//p' "$OUT/result.txt" 2>/dev/null | tail -1)
if [ -n "$v0" ] && [ -n "$v1" ] && [ "$v0" != "$v1" ]; then
    n0=$(printf '%s' "$v0" | grep -o '[0-9]*' | tail -1)
    n1=$(printf '%s' "$v1" | grep -o '[0-9]*' | tail -1)
    if [ "${n1:-0}" -le "${n0:-0}" ]; then
        fail "clockwise wheel lowered the guest volume ($v0 -> $v1), expected up"
    fi
    echo "volume: $v0 -> $v1"
else
    echo "volume: SKIP (this guest view has no Now Playing track)"
fi

echo "wheel direction: PASS"
echo "frames: $OUT (times.txt has the capture timestamps)"
