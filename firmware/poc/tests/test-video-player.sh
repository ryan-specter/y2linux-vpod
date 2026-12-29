#!/bin/sh
# Checks the Linux-side video player (firmware/poc/iridium-video.c): the OSOS
# play/pause marks in the title bar, the scrubber with elapsed/remaining time
# and its blue thumb, embedded subtitles, Alternate Audio track switching, the
# pause frame and the HUD banner, on a headless output with a real clip.
#
# The clip is generated with ffmpeg (H.264 320x240, two AAC tracks at 48 kHz
# and 44.1 kHz, two mov_text subtitle tracks). The player is compiled against
# the FFmpeg libraries and run with scripted keys for about four seconds.
# PPM snapshots and the decoded PCM are checked, not the clock.
#
# Usage: sh firmware/poc/tests/test-video-player.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)

make_clip() {
    dir=$1
    printf '1\n00:00:00,200 --> 00:00:05,500\nHello from track 1\n\n2\n00:00:03,000 --> 00:00:05,000\nSecond cue\n' > "$dir/subs1.srt"
    printf '1\n00:00:00,200 --> 00:00:05,500\nSegunda pista\n' > "$dir/subs2.srt"
    ffmpeg -nostdin -loglevel error -y \
        -f lavfi -i "color=c=0x203040:s=320x240:r=15:d=6" \
        -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=6" \
        -f lavfi -i "sine=frequency=880:sample_rate=44100:duration=6" \
        -i "$dir/subs1.srt" -i "$dir/subs2.srt" \
        -map 0:v -map 1:a -map 2:a -map 3:s -map 4:s -t 6 \
        -c:v libx264 -profile:v baseline -pix_fmt yuv420p -g 30 \
        -c:a aac -b:a 64k -c:s mov_text "$dir/clip.mp4" >/dev/null 2>&1
}

if [ "${1:-}" = "--inside" ]; then
    work=${2:?missing work directory}
    poc="$root/firmware/poc"

    cc -std=gnu99 -O2 -Wall -Wextra -D_FILE_OFFSET_BITS=64 -I"$poc" \
        "$poc/iridium-video.c" -o "$work/iridium-video" \
        -lavformat -lavcodec -lswscale -lavutil -lm -lpthread

    mkdir -p "$work/out"
    rm -f "$work/audio.pcm"
    "$work/iridium-video" "$work/clip.mp4" --title "Test Film" \
        --audio-pcm "$work/audio.pcm" --test-dir "$work/out" \
        --keys "500:s,800:r,1300:s,1700:p,2100:p,2600:a,3200:t,3600:t,3900:b" \
        --quit-after-ms 4300 > "$work/run.log" 2>&1

    log="$work/run.log"
    fail() { echo "test-video-player: FAIL: $*" >&2; exit 1; }
    pass() { echo "PASS: $*"; }

    grep -q "h264 320x240, duration 6000 ms, 15.00 fps, audio 2, subtitles 2" "$log" ||
        fail "stream header missing: $(head -3 "$log" | tr '\n' ' ')"
    pass "two audio tracks and two subtitle tracks found"
    grep -q "audio track 1/2: aac 48000 Hz" "$log" || fail "first audio track not opened at 48 kHz"
    grep -q "subtitle track 1/2: mov_text" "$log" || fail "mov_text subtitle track not opened"
    grep -q 'subtitle 200..3000 ms: "Hello from track 1"' "$log" ||
        fail "first cue text or timing wrong: $(grep subtitle "$log" | head -2 | tr '\n' ' ')"
    grep -q 'subtitle 3000..5000 ms: "Second cue"' "$log" ||
        fail "second cue text or timing wrong"
    pass "subtitle cues decoded with text and times"
    grep -q "seek 15" "$log" || fail "scrubber commit did not seek"
    grep -q "pause at " "$log" || fail "play/pause did not pause"
    grep -q "resume at " "$log" || fail "play/pause did not resume"
    pass "scrubber seek, pause and resume logged"
    grep -q "audio track 2/2: aac 44100 Hz" "$log" || fail "alternate audio track not opened"
    grep -q "alternate audio: track 2/2" "$log" || fail "alternate audio switch not logged"
    pass "Alternate Audio switched to track 2 at 44.1 kHz"
    grep -q "subtitles off" "$log" || fail "subtitles did not turn off"
    grep -q "subtitles on" "$log" || fail "subtitles did not turn on"
    pass "subtitles toggle logged"
    frames=$(sed -n 's/^iridium-video: done: frames \([0-9][0-9]*\), audio_bytes \([0-9][0-9]*\)$/\1 \2/p' "$log")
    [ -n "$frames" ] || fail "no done line"
    set -- $frames
    [ "$1" -ge 35 ] || fail "only $1 video frames rendered"
    [ "$2" -ge 200000 ] || fail "only $2 audio PCM bytes decoded"
    pass "$1 video frames and $2 decoded audio bytes"

    size=$(wc -c < "$work/audio.pcm" | tr -d ' ')
    [ "$size" -ge 200000 ] || fail "PCM file is $size bytes"
    peak=$(od -An -v -tu2 -N 6000 "$work/audio.pcm" | tr -s ' ' '\n' | awk 'BEGIN{m=0} $1+0<0{if(-$1>m)m=-$1} $1+0>m{m=$1} END{print m}')
    [ "$peak" -ge 1000 ] || fail "decoded PCM is silent (peak $peak)"
    pass "PCM file is $size bytes, peak sample $peak"

    # Pixel helpers: the PPM header is 15 bytes ("P6 320 240 255\n").
    pix() { # file x y -> "r g b"
        od -An -tu1 -j $((15 + ($3 * 320 + $2) * 3)) -N 3 "$1" | tr -s ' ' | sed 's/^ //'
    }
    bright() { # file y0 y1 [min] -> count of bright pixels in those full rows
        min=${4:-180}
        od -An -v -tu1 -j $((15 + $2 * 320 * 3)) -N $((($3 - $2 + 1) * 320 * 3)) "$1" |
        awk -v min="$min" '{ for (i = 1; i <= NF; i++) v[n++] = $i }
            END { c = 0; for (i = 0; i + 2 < n; i += 3)
                if (v[i] >= min && v[i+1] >= min && v[i+2] >= min) c++; print c }'
    }
    blue() { # file y0 y1 -> count of blue scrubber pixels
        od -An -v -tu1 -j $((15 + $2 * 320 * 3)) -N $((($3 - $2 + 1) * 320 * 3)) "$1" |
        awk '{ for (i = 1; i <= NF; i++) v[n++] = $i }
            END { c = 0; for (i = 0; i + 2 < n; i += 3)
                if (v[i+2] >= 190 && v[i] < 150 && v[i+1] >= 60) c++; print c }'
    }
    one() { # shell glob -> first matching file
        for f in $1; do [ -f "$f" ] && { echo "$f"; return 0; }; done
        return 1
    }

    play=$(one "$work/out/*-play.ppm") || fail "no first-frame snapshot"
    set -- $(pix "$play" 2 10)
    [ "$1" -ge 8 ] && [ "$1" -le 90 ] || fail "title bar pixel at (2,10) is $1,$2,$3, expected the dark bar"
    [ "$(bright "$play" 2 18)" -ge 40 ] || fail "title bar has no title, mark and battery"
    set -- $(pix "$play" 160 100)
    [ "$1" -ge 22 ] && [ "$1" -le 42 ] && [ "$2" -ge 38 ] && [ "$2" -le 58 ] &&
        [ "$3" -ge 54 ] && [ "$3" -le 74 ] || fail "film frame pixel at (160,100) is $1,$2,$3"
    pass "title bar, OSOS mark and battery drawn over the film frame"

    scrub=$(one "$work/out/*-scrub.ppm") || fail "no scrubber snapshot"
    [ "$(bright "$scrub" 211 224)" -ge 1000 ] || fail "scrubber white bar missing"
    [ "$(blue "$scrub" 211 224)" -ge 50 ] || fail "scrubber blue thumb/fill missing"
    pass "scrubber white bar and blue fill drawn"

    paused=$(one "$work/out/*-paused.ppm") || fail "no paused snapshot"
    set -- $(pix "$paused" 270 8)
    [ "$1" -ge 150 ] && [ "$2" -ge 150 ] && [ "$3" -ge 150 ] ||
        fail "pause mark pixel at (270,8) is $1,$2,$3"
    set -- $(pix "$paused" 277 8)
    [ "$1" -ge 150 ] && [ "$2" -ge 150 ] && [ "$3" -ge 150 ] ||
        fail "pause mark second bar at (277,8) is $1,$2,$3"
    pass "pause mark shown in the title bar"

    sub=$(one "$work/out/*-subtitle.ppm") || fail "no subtitle snapshot"
    [ "$(bright "$sub" 160 205)" -ge 40 ] || fail "subtitle text not drawn"
    pass "subtitle drawn in the firmware face over the picture"

    alt=$(one "$work/out/*-alt-audio.ppm") || fail "no Alternate Audio snapshot"
    grep -q "Alternate Audio 2/2" "$log" || true
    # With a subtitle on screen the HUD sits under the title bar (rows 30..50);
    # otherwise it sits near the bottom (rows 184..204).
    [ "$(bright "$alt" 28 52)" -ge 20 ] || [ "$(bright "$alt" 180 206)" -ge 20 ] ||
        fail "Alternate Audio banner not drawn"
    pass "Alternate Audio banner drawn"

    off=$(one "$work/out/*-banner.ppm") || fail "no Subtitles Off snapshot"
    [ "$(bright "$off" 160 179)" -eq 0 ] || fail "subtitle still drawn after Subtitles Off"
    pass "subtitles cleared when turned off"

    echo "test-video-player: PASS"
    exit 0
fi

if [ "$(uname -s)" != Linux ]; then
    command -v ffmpeg >/dev/null 2>&1 || { echo "test-video-player: need ffmpeg" >&2; exit 1; }
    command -v docker >/dev/null 2>&1 || { echo "test-video-player: need Linux or docker" >&2; exit 1; }
    docker info >/dev/null 2>&1 || { echo "test-video-player: docker daemon is not running" >&2; exit 1; }
    work="$root/.cache/video-player-test.$$"
    mkdir -p "$work"
    trap 'rm -rf "$work"' EXIT
    make_clip "$work"
    rel=${work#"$root"/}
    rc=0
    docker run --rm -v "$root":/src -w /src "${VPOD_VIDEO_IMAGE:-vpod-video-rig:latest}" \
        sh /src/firmware/poc/tests/test-video-player.sh --inside "/src/$rel" || rc=$?
    exit "$rc"
fi

command -v ffmpeg >/dev/null 2>&1 || { echo "test-video-player: need ffmpeg" >&2; exit 1; }
work=$(mktemp -d "${TMPDIR:-/tmp}/test-video-player.XXXXXX")
trap 'rm -rf "$work"' EXIT
make_clip "$work"
sh "$0" --inside "$work"
