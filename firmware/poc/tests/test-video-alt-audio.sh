#!/bin/sh
# Alternate Audio: the movie audio index must cover every AAC track the guest
# can select, so the host picture follows the chosen track's clock.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
if [ "$(uname -s)" != Linux ]; then
    command -v docker >/dev/null 2>&1 || { echo "test-video-alt-audio: need Linux or docker" >&2; exit 1; }
    docker info >/dev/null 2>&1 || { echo "test-video-alt-audio: docker daemon is not running" >&2; exit 1; }
    exec docker run --rm -v "$root":/src -w /src "${VPOD_VIDEO_IMAGE:-debian:bookworm}" \
        /src/firmware/poc/tests/test-video-alt-audio.sh
fi
if ! command -v ffmpeg >/dev/null 2>&1 || ! command -v ffprobe >/dev/null 2>&1; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq ffmpeg >/dev/null
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-alt-audio.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

# Six-second video, a two-second 48 kHz AAC track and a six-second 44.1 kHz
# track: "Alternate Audio" switches from the short first track to the long
# second one, whose sample rate and clock are different.
ffmpeg -nostdin -loglevel error -y \
    -f lavfi -i "testsrc=size=160x120:rate=15:duration=6" \
    -f lavfi -i "sine=frequency=440:sample_rate=48000:duration=2" \
    -f lavfi -i "sine=frequency=880:sample_rate=44100:duration=6" \
    -map 0:v -map 1:a -map 2:a -t 6 \
    -c:v libx264 -profile:v baseline -pix_fmt yuv420p \
    -c:a aac -b:a 64k "$tmp/clip.mp4" >/dev/null 2>&1
ffmpeg -nostdin -loglevel error -y -i "$tmp/clip.mp4" -map 0:a:1 -c:a copy -f adts "$tmp/track2.aac"

expected=$(ffprobe -v error -select_streams a -count_packets \
    -show_entries stream=nb_read_packets -of csv=p=0 "$tmp/clip.mp4" |
    awk '{ s += $1 } END { print s }')

cc -std=gnu99 -O2 -Wall -Wextra -Wno-unused-function -I"$root/firmware/runner" \
    "$here/test-video-alt-audio.c" -o "$tmp/test-video-alt-audio" -lm
"$tmp/test-video-alt-audio" "$tmp/clip.mp4" "$expected" "$tmp/track2.aac"
