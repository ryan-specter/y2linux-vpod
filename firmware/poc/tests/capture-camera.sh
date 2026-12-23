#!/bin/sh
# Record the Mac camera and microphone while a device test runs.
#
# The frame number in cam-NNNNNN.jpg is the camera's own frame clock (30 fps
# requested). first-frame.epoch is the wall-clock epoch of the first JPEG
# written, so a device event with an epoch can be mapped to the first camera
# frame that could show it. The microphone file is the same capture, so its
# duration is the measured capture length and the frame count over it is the
# real fps (the requested rate is not trusted).
#
# A dead or failed capture is an error: ffmpeg's status is checked and a
# zero-frame run exits 1 with its log, so no caller can mistake it for a pass.
#
# usage: capture-camera.sh OUTDIR SECONDS [CAMERA_INDEX]
set -eu

out=${1:?usage: capture-camera.sh OUTDIR SECONDS [CAMERA_INDEX]}
secs=${2:-60}
cam=${3:-0}
FFMPEG=${FFMPEG:-ffmpeg}
FFPROBE=${FFPROBE:-ffprobe}

mkdir -p "$out"
rm -f "$out"/cam-*.jpg "$out"/mic.wav "$out"/*.txt "$out"/*.epoch
date +%s.%N > "$out/start.epoch"

status=0
"$FFMPEG" -hide_banner -loglevel error -y \
    -f avfoundation -framerate 30 -video_size 640x480 -t "$secs" -i "${cam}:0" \
    -frame_pts 1 -q:v 3 "$out/cam-%06d.jpg" \
    -ac 1 -ar 48000 "$out/mic.wav" > "$out/ffmpeg.log" 2>&1 || status=$?
date +%s.%N > "$out/end.epoch"

if [ "$status" -ne 0 ]; then
    echo "camera: ffmpeg failed (exit $status); see $out/ffmpeg.log" >&2
    cat "$out/ffmpeg.log" >&2 2>/dev/null || true
    exit 1
fi

n=$(ls "$out"/cam-*.jpg 2>/dev/null | wc -l | tr -d ' ')
if [ "${n:-0}" -lt 2 ]; then
    echo "camera: no frames captured (see $out/ffmpeg.log)" >&2
    cat "$out/ffmpeg.log" >&2 2>/dev/null || true
    exit 1
fi

first=$(ls "$out"/cam-*.jpg | head -1)
last=$(ls "$out"/cam-*.jpg | tail -1)
first_epoch=$(stat -f %m "$first")
last_epoch=$(stat -f %m "$last")
first_num=${first##*-}; first_num=${first_num%.jpg}
last_num=${last##*-}; last_num=${last_num%.jpg}
printf '%s\n' "$first_epoch" > "$out/first-frame.epoch"

# The mic duration is the measured capture length; the frame count over it is
# the real fps. The JPEG mtimes give a second, independent span from the frame
# timestamps themselves (the coarse 1 s stat resolution is the limit there).
dur=$("$FFPROBE" -v error -show_entries format=duration -of default=nw=1:nk=1 "$out/mic.wav" 2>/dev/null || echo 0)
fps=$(awk -v n="$n" -v d="$dur" 'BEGIN{printf "%.2f", (d>0 ? n/d : 0)}')
span=$(awk -v n="$n" -v f="$first_epoch" -v l="$last_epoch" \
    'BEGIN{printf "%.2f", (l>f ? (n-1)/(l-f) : 0)}')
{
    echo "frames $n"
    echo "mic_seconds $dur"
    echo "fps $fps"
    echo "fps_from_jpeg_mtimes $span"
    echo "first_frame $first"
    echo "first_frame_number $first_num"
    echo "first_frame_epoch $first_epoch"
    echo "last_frame $last"
    echo "last_frame_number $last_num"
    echo "last_frame_epoch $last_epoch"
} > "$out/frames.txt"
echo "camera: $n frames over ${dur}s = $fps fps; first frame $first at $first_epoch" | tee "$out/fps.txt"
echo "camera: $n frames (JPEG mtimes span ${span} fps); frame N is at first_frame_epoch + (N-$first_num)/$fps"
