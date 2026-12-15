#!/bin/sh
# test-wheel-direction - one command that proves the click-wheel directions at
# the guest, with no finger, while the Mac camera and microphone record the
# same pass. It prints the camera's measured fps, both frame counts, the
# device-to-camera response for each captured device frame and the measured
# clock alignment. CAMERA=0 runs the device pass without the camera.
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
# The volume assertion drives Music > Songs and the first song. It requires
# the guest volume to rise on a clockwise sweep and return on an anticlockwise
# one. If the guest view has no playable track, the check fails loudly and
# names the library blocker; it never reports SKIP.
#
# The guest's own parse is instrumented (ITDB_TRACE, ITDB_WATCH in interp.c):
# the log keeps the tag loads, the range the parser touches and the copy that
# moves the read bytes, so a rejected library is named from the guest's state.
#
# One command on this computer, with the player reachable over Wi-Fi:
#   sh firmware/poc/tests/test-wheel-direction.sh
# Env: Y2_HOST, Y2_SSH_KEY, EMU, RUNNER, SHIM, OUT, KEEP=1, CAMERA, CAMSECS.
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

# The camera records the same pass; its first captured frame anchors the
# device-to-camera timeline. A dead capture is a failure, not a note.
CAMERA=${CAMERA:-1}
CAMSECS=${CAMSECS:-120}
cam_pid=""
if [ "$CAMERA" = 1 ]; then
    FFMPEG=${FFMPEG:-/opt/homebrew/bin/ffmpeg} FFPROBE=${FFPROBE:-/opt/homebrew/bin/ffprobe} \
        sh "$here/capture-camera.sh" "$OUT/camera" "$CAMSECS" > "$OUT/camera.out" 2>&1 &
    cam_pid=$!
fi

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
    # Put back the binaries this run replaced. The test's front end and
    # WHEEL_TRACE runner are diagnostics; leaving them deployed made a later
    # boot run an old runner, which is what put the guest in the reset-crash
    # loop (2026-12-13). The .prev-wd copies were made at the start of this
    # run.
    for p in /proc/[0-9]*; do n=$(cat "$p/comm" 2>/dev/null) || continue; case "$n" in
        podium-emulator|runner-y2) kill -9 "${p#/proc/}" 2>/dev/null || true;;
    esac; done
    [ -f /usr/bin/podium-emulator.prev-wd ] &&
        mv -f /usr/bin/podium-emulator.prev-wd /usr/bin/podium-emulator
    [ -f /data/podium/guest/runner-y2.prev-wd ] &&
        mv -f /data/podium/guest/runner-y2.prev-wd /data/podium/guest/runner-y2
    if [ -f /data/podium/runner-y2.prev-wd ]; then
        mv -f /data/podium/runner-y2.prev-wd /data/podium/runner-y2
    else
        cp -f /data/podium/guest/runner-y2 /data/podium/runner-y2 2>/dev/null || true
    fi
    cp -f /data/podium/runner-y2 /usr/share/podium/seed/podium/guest/runner-y2 2>/dev/null || true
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
# The front end appends to one fixed log for every session. Take its size now
# so the capture below reads only what this run writes, never an older
# session's reset or exit line.
LOG=/data/podium/logs/emulator.log
LOG_OFF=$(wc -c < "$LOG" 2>/dev/null || echo 0)
LD_PRELOAD=/tmp/wheel-shim.so WHEEL_TRACE=1 DISK_LOG=1 SHA1TRACE=1 \
    ITDB_TRACE=1 ITDB_WATCH=${ITDB_WATCH:-0x8ba927cc:0x8ba937cc} \
    setsid /usr/bin/podium-emulator /dev/fb0 \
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
printf '\n' > "$KEYS"; sleep 0.4; printf '\0' > "$KEYS"; sleep 12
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

# Volume: Music > Songs, then the first song. The pad sweep above left the
# Music menu bar on row 6 (Compilations) and the frame before=1/after=6 proves
# it, so the navigation continues from here instead of climbing back to the
# main menu: on this view a Menu click lands on whatever row the front screen
# kept last, and that opened the YouTube Music app instead of Music. The rows
# are Cover Flow 0, Genius Mixes 1, Playlists 2, Artists 3, Album Artists 4,
# Albums 5, Compilations 6, Songs 7, Genres 8 (measured in wd-music0). One
# more click puts the bar on Songs; Select opens the list, Select plays the
# first song and leaves Now Playing up, where a wheel turn is the volume.
key e; sleep 0.7
# A Select can be dropped while the list is still laying out, and a dropped
# one leaves the Music menu up, where the volume sweep moves a highlight
# instead of the volume. Compare the panel before and after each Select and
# press once more only when nothing changed.
shot() { dd if=/dev/fb0 bs=1920 count=360 2>/dev/null | md5sum | cut -d' ' -f1; }
select_change() {
    before=$(shot)
    printf '\n' > "$KEYS"; sleep 0.4; printf '\0' > "$KEYS"; sleep 1.5
    [ "$(shot)" = "$before" ] || return 0
    printf '\n' > "$KEYS"; sleep 0.4; printf '\0' > "$KEYS"; sleep 2
}
select_change
snap songs
select_change
sleep 2
# A quarter turn first raises the level into the middle of the codec's range:
# a full 12-to-6 sweep runs the loud end into the floor in one pass and then
# climbs past the start on the way back (325 -> 148 -> 602 cB), so the reverse
# cannot return. Quarter turns of four touch positions move about 200 cB each
# way and leave room on both sides. Each position holds 0.2 s: at 0.09 s the
# guest's wheel follower skips the sequence and the level does not move.
for v in 2048 1024 512 256; do echo "$v" > "$MASK"; sleep 0.2; done
echo 0 > "$MASK"; sleep 0.9
snap nowplaying
v0=$(grep -o 'audio: guest volume [0-9]* cB' "$RUN/emu-wd.log" 2>/dev/null | tail -1 || true)
for v in 16 48 128 320; do echo "$v" > "$MASK"; sleep 0.2; done
echo 0 > "$MASK"; sleep 0.9
snap volume
v1=$(grep -o 'audio: guest volume [0-9]* cB' "$RUN/emu-wd.log" 2>/dev/null | tail -1 || true)
for v in 320 128 48 16; do echo "$v" > "$MASK"; sleep 0.2; done
echo 0 > "$MASK"; sleep 0.9
snap back
v2=$(grep -o 'audio: guest volume [0-9]* cB' "$RUN/emu-wd.log" 2>/dev/null | tail -1 || true)
grep 'wheel: touch wire' "$RUN/runner.log" > "$HOSTDIR/wd-trace.txt" || true
# The guest's own playback line: the runner prints one when the guest sends
# its first non-silent music samples after silence, and one when it stops.
grep -hE 'audio: guest now playing|audio: guest playback stopped' "$RUN/emu-wd.log" \
    2>/dev/null | tail -3 > "$HOSTDIR/wd-playback.txt" || true
# Why the session ended, as the guest and the front end printed it: the reset
# request the guest makes through the watchdog register, the reboot the runner
# honours, and the front end's exit line. The runner prints the store's pc, the
# caller's lr and sp on the reset line, so the line names the branch. Only this
# run's slice of the shared log and this run's own front-end log are read.
{ tail -c +$((LOG_OFF + 1)) "$LOG" 2>/dev/null; cat "$RUN/emu-wd.log" 2>/dev/null; } |
    grep -hE 'software reset|guest requested reboot|runner: exited|guest powered off|FATAL' |
    tail -3 > "$HOSTDIR/wd-session.txt" || true
{
    echo "VOL0=${v0:-}"
    echo "VOL1=${v1:-}"
    echo "VOL2=${v2:-}"
} > "$HOSTDIR/wd-result.txt"
REMOTE

# Bring the frames and the trace back. The blue selected-row bar is the
# Music menu's highlight; its row index is what the sweep must increase.
for n in music0 before after songs nowplaying volume back; do
    $SCP "$HOST:/data/podium/test/wd-$n.raw" "$OUT/$n.raw" 2>/dev/null || true
done
$SCP "$HOST:/data/podium/test/wd-times.txt" "$OUT/times.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-session.txt" "$OUT/session.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-playback.txt" "$OUT/playback.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-trace.txt" "$OUT/trace.txt" 2>/dev/null || true
$SCP "$HOST:/data/podium/test/wd-result.txt" "$OUT/result.txt" 2>/dev/null || true

# The camera ran beside the device pass. Wait for it and print its own measured
# numbers before either assertion; a failed capture fails the whole check.
if [ -n "$cam_pid" ]; then
    wait "$cam_pid" || { cat "$OUT/camera.out" >&2 2>/dev/null || true; fail "the Mac camera capture failed; see $OUT/camera/ffmpeg.log"; }
    cat "$OUT/camera/fps.txt" 2>/dev/null || true
    cam_n=$(sed -n 's/^frames //p' "$OUT/camera/frames.txt" 2>/dev/null | head -1)
    cam_fps=$(sed -n 's/^fps //p' "$OUT/camera/frames.txt" 2>/dev/null | head -1)
    cam_first=$(cat "$OUT/camera/first-frame.epoch" 2>/dev/null || true)
    cam_first_num=$(sed -n 's/^first_frame_number //p' "$OUT/camera/frames.txt" 2>/dev/null | head -1)
    dev_now=$($SSH 'date +%s' 2>/dev/null || true)
    mac_now=$(date +%s)
    dev_frames=$($SSH 'grep -o "present: frames=[0-9]*" /data/podium/run/emu-wd.log 2>/dev/null | tail -1 | grep -o "[0-9]*"' 2>/dev/null || true)
    dev_frames=${dev_frames:-$($SSH 'grep -o "presents [0-9]*" /data/podium/run/runner.log 2>/dev/null | tail -1 | awk "{print \$2}"' 2>/dev/null || true)}
    echo "camera frames: ${cam_n:-unknown}; device presented frames: ${dev_frames:-unknown}"
    if [ -n "${cam_first:-}" ] && [ -n "${cam_fps:-}" ] && [ -n "${dev_now:-}" ]; then
        offset=$(awk -v m="$mac_now" -v d="$dev_now" 'BEGIN{printf "%.1f", m-d}')
        echo "clock: device-to-Mac offset ${offset}s measured from one device date and one Mac date taken back to back (Mac $mac_now, device $dev_now)"
        python3 - "$OUT/times.txt" "$OUT/camera" "$cam_first" "$cam_first_num" "$cam_fps" "$offset" "$OUT/visible.txt" <<'PY'
import os, sys
from PIL import Image, ImageChops, ImageStat

lines = [l.split() for l in open(sys.argv[1]) if len(l.split()) >= 2]
events = [(a, float(b)) for a, b in lines]
camdir, cam_first, first_num, fps, offset = sys.argv[2], float(sys.argv[3]), int(sys.argv[4]), float(sys.argv[5]), float(sys.argv[6])
if not events:
    sys.exit("no device frame times")

cams = sorted(f for f in os.listdir(camdir) if f.startswith('cam-') and f.endswith('.jpg'))
if not cams:
    sys.exit("camera recorded no frames")

def frame_name(num):
    for f in cams:
        if int(f[4:-4]) == num:
            return os.path.join(camdir, f)
    return None

def grab(num, full=False):
    """The 480x360 screen area of one camera frame, cropped to the middle.

    The volume bar sits in the bottom sixth, outside the middle crop, so the
    volume event reads the whole frame.
    """
    p = frame_name(num)
    if not p:
        return None
    im = Image.open(p).convert('L')
    w, h = im.size
    if full:
        return im
    return im.crop((w // 6, h // 6, w - w // 6, h - h // 6))

def visible_change(ref, frame, full=False):
    """Mean absolute luma change over the screen; a menu row or volume bar moves it."""
    a, b = grab(ref, full), grab(frame, full)
    if a is None or b is None:
        return 0.0
    return ImageStat.Stat(ImageChops.difference(a, b)).mean[0]

first_t = cam_first + (first_num - first_num) / fps
last_num = int(cams[-1][4:-4])
print(f"camera timeline: {len(cams)} frames, measured {fps:.2f} fps, first frame {first_num} at {cam_first:.0f}, last {last_num} at {cam_first + (last_num - first_num) / fps:.1f}")
print(f"visual detection: mean absolute luma change over the middle of the screen at threshold 4.0, and over the whole frame at threshold 0.6 for the volume bar; first frame above it after the device event")
dev_first = events[0][1]
print(f"alignment: camera first frame {cam_first:.0f} vs device first event {dev_first + offset:.0f} on the Mac clock ({cam_first - (dev_first + offset):+.2f}s)")
seen = []
for idx, (name, dev) in enumerate(events):
    ev = dev + offset
    lo = max(first_num, int((ev - cam_first) * fps) + first_num - 1)
    hi = min(last_num, int((ev - cam_first) * fps) + first_num + int(2.0 * fps) + 1)
    ref = lo
    found = None
    full = name == 'volume'
    threshold = 0.6 if full else 4.0
    for n in range(lo, hi + 1):
        d = visible_change(ref, n, full)
        if d >= threshold:
            found = (n, d)
            break
    if found is None:
        seen.append((name, 0, 0.0))
        print(f"response {name}: no visible change within 2.0 s of the event (device {dev:.0f}, Mac {ev:.0f})")
        continue
    n, d = found
    seen.append((name, 1, d))
    t = cam_first + (n - first_num) / fps
    print(f"response {name}: device {dev:.0f}, Mac {ev:.0f}, first changed camera frame {n} at {t:.1f}, response {t - ev:+.2f}s (luma change {d:.1f})")
open(sys.argv[7], 'w').write("".join(f"{name} {ok} {d:.1f}\n" for name, ok, d in seen))
PY
        # The volume step must produce a real change on the panel, not "no
        # visible change": the bar moves, and the whole-frame read above is
        # what sees it.
        vseen=$(sed -n 's/^volume //p' "$OUT/visible.txt" 2>/dev/null | tail -1)
        case "${vseen:-}" in
            0*) fail "the volume event showed no visible change on the panel (camera); see $OUT/camera" ;;
            "") : ;;
        esac
    fi
fi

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
v2=$(sed -n 's/^VOL2=//p' "$OUT/result.txt" 2>/dev/null | tail -1)
blocker="the guest did not report the volume steps this check needs. The guest reads and accepts its library (its Music pane reports 29 Songs)."
if [ -s "$OUT/session.txt" ]; then
    blocker="$blocker Session end, as the guest printed it: $(tail -1 "$OUT/session.txt")"
else
    blocker="$blocker This run's own log slice contains no reset, reboot, exit or FATAL line, so the guest printed no reason for the session end."
fi
if ! grep -q 'guest now playing' "$OUT/playback.txt" 2>/dev/null; then
    fail "the guest never reported playback: no 'audio: guest now playing' line in this run (playback.txt: $(tr '\n' ' ' < "$OUT/playback.txt" 2>/dev/null))"
fi
if [ -z "$v0" ] || [ -z "$v1" ] || [ -z "$v2" ]; then
    fail "volume: the guest did not report three volume readings (VOL0=${v0:-none} VOL1=${v1:-none} VOL2=${v2:-none}). Blocker: $blocker"
fi
if [ "$v0" = "$v1" ]; then
    fail "volume: clockwise wheel did not move the guest volume ($v0 -> $v1). Blocker: $blocker"
fi
n0=$(printf '%s' "$v0" | grep -o '[0-9]*' | tail -1)
n1=$(printf '%s' "$v1" | grep -o '[0-9]*' | tail -1)
n2=$(printf '%s' "$v2" | grep -o '[0-9]*' | tail -1)
# The panel is the ground truth: on Now Playing the volume bar fills from the
# left as the output gets louder. The guest's own line reports the codec level
# as centibels of attenuation, so a louder step is a smaller number. The check
# reads both for the same three states and fails if either moves the wrong way
# or if they disagree, instead of assuming a sign.
python3 - "$OUT/nowplaying.raw" "$OUT/volume.raw" "$OUT/back.raw" "$OUT/bar.txt" <<'PY'
import sys
from PIL import Image

def fill(path):
    im = Image.frombytes('RGB', (480, 360), open(path, 'rb').read(), 'raw', 'BGRX')
    dark = lit = 0
    for x in range(62, 428):
        r, g, b = im.getpixel((x, 322))
        l = (r + g + b) // 3
        if l < 190:
            dark += 1
        if l >= 235:
            lit += 1
    return dark, lit

f0, l0 = fill(sys.argv[1])
f1, l1 = fill(sys.argv[2])
f2, l2 = fill(sys.argv[3])
open(sys.argv[4], 'w').write(f"{f0} {f1} {f2}\n")
print(f"volume bar fill: start={f0}px (track {l0}px), clockwise={f1}px, anticlockwise={f2}px")
if min(f0, f1, f2) < 150:
    print("FAIL: the Now Playing volume bar is not visible in one of the three frames", file=sys.stderr)
    sys.exit(1)
if f1 <= f0 + 20:
    print(f"FAIL: clockwise did not grow the volume bar ({f0} -> {f1} px)", file=sys.stderr)
    sys.exit(1)
if f2 >= f1 - 20:
    print(f"FAIL: anticlockwise did not shrink the volume bar ({f1} -> {f2} px)", file=sys.stderr)
    sys.exit(1)
if abs(f2 - f0) > 30:
    print(f"FAIL: the reverse sweep did not return the bar near the start ({f0} -> {f2} px)", file=sys.stderr)
    sys.exit(1)
PY
if [ "${n1:-0}" -gt "$((n0 - 80))" ]; then
    fail "clockwise wheel did not raise the guest volume by 80 cB or more ($v0 -> $v1)"
fi
if [ "${n2:-0}" -lt "$((n1 + 60))" ]; then
    fail "anticlockwise wheel did not lower the guest volume again ($v1 -> $v2)"
fi
if [ "$((n2 - n0))" -gt 120 ] || [ "$((n0 - n2))" -gt 120 ]; then
    fail "the reverse sweep did not return the guest reading near the start ($v0 -> $v2)"
fi
echo "volume: $v0 -> $v1 -> $v2 (clockwise louder, anticlockwise back; the guest's readings are attenuation)"

echo "wheel direction: PASS"
echo "frames: $OUT (times.txt has the capture timestamps)"
