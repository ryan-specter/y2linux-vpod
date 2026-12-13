#!/bin/sh
# Record the Mac camera and microphone while a device test runs.
# It writes JPEG frames with frame numbers, a start epoch and the measured fps,
# so device captures can be lined up with the Mac frames.
# usage: capture-camera.sh OUTDIR SECONDS [CAMERA_INDEX]
set -eu
out=${1:?usage: capture-camera.sh OUTDIR SECONDS [CAMERA_INDEX]}
secs=${2:-60}
cam=${3:-0}
mkdir -p "$out"
date +%s.%N > "$out/start.epoch"
# -t is an input option here so that it limits BOTH outputs. On the output
# side it would stop the JPEG stream but let the microphone run forever.
ffmpeg -hide_banner -loglevel error -y \
    -f avfoundation -framerate 30 -video_size 640x480 -t "$secs" -i "${cam}:0" \
    -frame_pts 1 -q:v 3 "$out/cam-%06d.jpg" \
    -ac 1 -ar 48000 "$out/mic.wav" > "$out/ffmpeg.log" 2>&1 || true
date +%s.%N > "$out/end.epoch"
n=$(ls "$out"/cam-*.jpg 2>/dev/null | wc -l | tr -d ' ')
first=$(ls "$out"/cam-*.jpg 2>/dev/null | head -1)
if [ -n "$first" ]; then stat -f %m "$first" > "$out/first-frame.epoch"; fi
if [ "$n" -eq 0 ]; then
    echo "camera: no frames (see $out/ffmpeg.log)" >&2
    exit 1
fi
# The frame number is the camera's own clock (30 fps). The wall clock above
# includes ffmpeg's two-second startup, so use the frames for the real rate.
last=$(ls "$out"/cam-*.jpg 2>/dev/null | tail -1)
last=${last##*-}; last=${last%.jpg}
capture=$(awk -v l="${last:-0}" 'BEGIN{printf "%.2f", l/30}')
fps=$(awk -v n="$n" -v c="$capture" 'BEGIN{printf "%.1f", (c>0 ? n/c : 0)}')
echo "$n frames over ${capture}s of camera time = $fps fps" | tee "$out/fps.txt"
echo "frames: $out/cam-NNNNNN.jpg (frame N is N/30 s after first-frame.epoch;"
echo "start.epoch is the ffmpeg launch, about 2 s earlier)"
