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


# A fake player and capture tools check the level request without a device or a
# microphone: 15% must reach Master as -16.5 dB, with the percentage fallback
# still in the same remote command for a codec that has no dB control.
real_ffmpeg=$(command -v ffmpeg)
mkdir -p "$tmp/bin"
cat > "$tmp/bin/ssh" <<'EOF'
#!/bin/sh
printf '%s\n' "$*" >> "$SSH_LOG"
case "$*" in
    *"amixer -q sset Master --"*) exit "${SSH_DB_RC:-0}" ;;
esac
exit 0
EOF
cat > "$tmp/bin/ffmpeg" <<'EOF'
#!/bin/sh
for last; do :; done
case "$*" in
    *avfoundation*)
        exec "$REAL_FFMPEG" -hide_banner -loglevel error -f lavfi \
            -i "sine=frequency=440:sample_rate=48000:duration=2" -y "$last" ;;
esac
exec "$REAL_FFMPEG" "$@"
EOF
cat > "$tmp/bin/arecord" <<'EOF'
#!/bin/sh
for last; do :; done
exec "$REAL_FFMPEG" -hide_banner -loglevel error -f lavfi \
    -i "sine=frequency=440:sample_rate=48000:duration=2" -y "$last"
EOF
printf '#!/bin/sh\nexit 0\n' > "$tmp/bin/pactl"
printf '#!/bin/sh\nexit 0\n' > "$tmp/bin/amixer"
chmod +x "$tmp/bin/ssh" "$tmp/bin/ffmpeg" "$tmp/bin/arecord" "$tmp/bin/pactl" "$tmp/bin/amixer"
capture_level() {
    out=$1
    rc_db=$2
    log=$out.ssh
    : > "$log"
    rc=0
    SSH_LOG=$log SSH_DB_RC=$rc_db REAL_FFMPEG=$real_ffmpeg PATH="$tmp/bin:$PATH" \
        "$tool" --host fake@player --identity "$tmp/no-key" --seconds 2 --plain 15 \
        --out "$out" >"$out.log" 2>&1 || rc=$?
    [ "$rc" -eq 0 ] || fail "the fake capture exited $rc, not 0: $(cat "$out.log")"
    echo "$log"
}

log=$(capture_level "$tmp/out-level" 0)
grep -q "amixer -q sset Master -- '-16.5dB'" "$log" ||
    fail "Master is not set to -16.5 dB for 15%"
grep -q "output level 15% (-16.5 dB amplitude" "$tmp/out-level/report.txt" ||
    fail "the report does not state the dB amplitude"
pass "15% requests -16.5 dB on the player"

log=$(capture_level "$tmp/out-fallback" 1)
grep -q "amixer -q sset Master -- '-16.5dB' 2>/dev/null || amixer -q sset Master '15'%" "$log" ||
    fail "the percentage fallback is missing when dB is refused: $(cat "$log")"
pass "a codec without dB support gets the percentage fallback"

echo "test-audio-mic-check: ok ($count checks)"
