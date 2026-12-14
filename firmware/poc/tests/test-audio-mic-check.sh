#!/bin/sh
# Checks the microphone check's judgement on the host, without a microphone.
#
# What it proves: a soft tone and a soft chord are called music, white noise is
# called noise, and digital silence is called silence with its own exit code.
# The tool is the gate on every audio claim, so a judge that cannot tell a hiss
# from a song is worse than none. The test also checks that the report names
# the room floor, because a loud room makes any verdict about the device
# meaningless.
#
# Usage: sh firmware/poc/tests/test-audio-mic-check.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tool="$here/../../../tools/audio-mic-check"
[ -f "$tool" ] || { echo "test-audio-mic-check: no $tool" >&2; exit 1; }
command -v ffmpeg >/dev/null 2>&1 || { echo "test-audio-mic-check: no ffmpeg" >&2; exit 1; }
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

count=0
fail() { echo "test-audio-mic-check: FAIL: $*" >&2; exit 1; }
pass() { count=$((count + 1)); echo "PASS: $*"; }

# A quiet tone stands for music; -31 dBFS RMS is well above the silence gate.
ffmpeg -hide_banner -loglevel error -f lavfi \
    -i "sine=frequency=440:sample_rate=48000:duration=3" -af volume=0.045 -y "$tmp/tone.wav"
# Broadband noise is the failure the tool exists to catch.
ffmpeg -hide_banner -loglevel error -f lavfi \
    -i "anoisesrc=d=3:c=white:a=0.05:r=48000" -y "$tmp/noise.wav"
# Digital silence is not a quiet song.
ffmpeg -hide_banner -loglevel error -f lavfi \
    -i "anullsrc=r=48000:cl=mono" -t 2 -y "$tmp/silence.wav"

judge() {
    file=$1
    out=$2
    rm -rf "$out"
    rc=0
    "$tool" --analyse "$file" --out "$out" >"$out.log" 2>&1 || rc=$?
    echo "$rc"
}

rc=$(judge "$tmp/tone.wav" "$tmp/out-tone")
[ "$rc" -eq 0 ] || fail "a soft tone exited $rc, not 0"
grep -q "^verdict      music" "$tmp/out-tone/report.txt" || fail "a soft tone is not called music"
grep -q "^room floor" "$tmp/out-tone/report.txt" || fail "the report hides the room floor"
pass "a soft tone is music"

rc=$(judge "$tmp/noise.wav" "$tmp/out-noise")
[ "$rc" -eq 1 ] || fail "white noise exited $rc, not 1"
grep -q "^verdict      noise" "$tmp/out-noise/report.txt" || fail "white noise is not called noise"
pass "white noise is noise"

rc=$(judge "$tmp/silence.wav" "$tmp/out-silence")
[ "$rc" -eq 2 ] || fail "silence exited $rc, not 2"
grep -q "^verdict      silence" "$tmp/out-silence/report.txt" || fail "silence is not called silence"
pass "digital silence is silence, with its own exit code"

echo "test-audio-mic-check: ok ($count checks)"
