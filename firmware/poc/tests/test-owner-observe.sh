#!/bin/sh
# test-owner-observe: the Mac camera and microphone actually run, and the
# player probe names whether automated Y2 input can follow.
#
# A unit test is not a substitute for this. On Darwin the test fails when
# tools/cam-shot writes no frame or the microphone records no samples. It
# never takes /data/podium/LOCK and never starts or stops a guest. When the
# Y2 answers SSH, the next command is tools/e2e-guest.sh --no-restart. When
# it does not, the next command is a Colima guest boot with stdin keys
# (runner stdin: \n Select, e/q wheel, M Menu). Non-Darwin hosts skip:
# this lab's camera is the Mac FaceTime device.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
fail() { echo "FAIL: $*" >&2; exit 1; }

if [ "$(uname -s)" != Darwin ]; then
    echo "SKIP: owner-observe camera/mic runs on the Mac lab"
    exit 0
fi

out=${OWNER_OBSERVE_OUT:-$root/firmware/.cache/tests/owner-observe}
mkdir -p "$out"
"$root/tools/cam-shot" "$out/cam.png" || fail "tools/cam-shot wrote no frame"
[ -s "$out/cam.png" ] || fail "camera frame is empty"

ffmpeg -y -loglevel error -f avfoundation -i ":0" -t 2 -ac 1 -ar 48000 "$out/mic.wav" \
    || fail "microphone capture failed"
[ -s "$out/mic.wav" ] || fail "microphone file is empty"
# 2 s of 16-bit mono 48 kHz is 192044 bytes with a WAV header; refuse a stub.
sz=$(wc -c < "$out/mic.wav" | tr -d ' ')
[ "$sz" -gt 100000 ] || fail "microphone capture too short ($sz bytes)"

y2=down
for h in 192.168.1.90 10.42.0.1; do
    if ping -c 1 -W 1000 "$h" >/dev/null 2>&1; then
        y2=$h
        break
    fi
done
echo "test-owner-observe: camera $out/cam.png mic $out/mic.wav y2=$y2"
if [ "$y2" = down ]; then
    echo "test-owner-observe: Y2 unreachable; drive VM guest stdin keys next, label player not verified"
else
    echo "test-owner-observe: Y2 $y2 answers ping; drive tools/e2e-guest.sh --host root@$y2 --no-restart and pair cam-shot"
fi
echo "test-owner-observe: PASS"
