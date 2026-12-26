#!/bin/sh
# Real C timing: video.c take_frame against podium-video. A first frame that is
# 3 s late (a jump on the Y2, measured 26 Dec) while the sound runs on must
# still be followed by a film at its full picture rate.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../../.." && pwd)
if [ "$(uname -s)" != Linux ]; then
    command -v docker >/dev/null 2>&1 || { echo "test-video-catchup: need Linux or docker" >&2; exit 1; }
    docker info >/dev/null 2>&1 || { echo "test-video-catchup: docker daemon is not running" >&2; exit 1; }
    exec docker run --rm -v "$root":/src -w /src "${VPOD_VIDEO_IMAGE:-debian:bookworm}" \
        /src/firmware/poc/tests/test-video-catchup.sh
fi

if ! command -v cc >/dev/null 2>&1 || ! pkg-config --exists libavformat libavcodec libswscale libavutil 2>/dev/null; then
    export DEBIAN_FRONTEND=noninteractive
    apt-get update -qq
    apt-get install -y -qq gcc libc6-dev pkg-config ffmpeg \
        libavformat-dev libavcodec-dev libswscale-dev libavutil-dev >/dev/null
fi

grep -F 'pts < audible - 400' "$root/firmware/runner/video.c" >/dev/null

tmp=$(mktemp -d "${TMPDIR:-/tmp}/test-video-catchup.XXXXXX")
trap 'rm -rf "$tmp"' EXIT

ffmpeg -y -f lavfi -i testsrc=size=320x240:rate=25 -f lavfi -i sine=frequency=440:sample_rate=48000 \
    -t 8 -c:v libx264 -pix_fmt yuv420p -c:a aac -shortest "$tmp/clip.mp4" >/dev/null 2>&1

cc -O2 -Wall -Wno-unused-function -I"$root/firmware/runner" \
    "$here/test-video-catchup.c" -o "$tmp/test-video-catchup" -lm
cc -O2 -Wall -I/usr/include "$root/firmware/poc/podium-video.c" -o "$tmp/podium-video" \
    $(pkg-config --cflags --libs libavformat libavcodec libswscale libavutil)

cat > "$tmp/delayed.sh" <<EOF
#!/bin/sh
sleep 3
exec "$tmp/podium-video" "\$@"
EOF
chmod 755 "$tmp/delayed.sh"

"$tmp/test-video-catchup" "$tmp/clip.mp4" "$tmp/podium-video" "$tmp/delayed.sh"
