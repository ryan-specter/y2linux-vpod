#!/bin/sh
# The Classic video block's decoder (firmware/runner/vpu.c) against FFmpeg.
#
# Encodes short baseline clips that each stress one part of the format, decodes
# them through vpu.c the way the guest's driver drives the block (vpu-check.c),
# and compares every picture byte for byte. Runs with the address and
# undefined-behaviour sanitizers, plus one pass over the worker thread.
#
# Needs a C compiler and an FFmpeg with libx264; without the latter it says so
# and stops with status 77 (skipped), never with a pass.
#   KEEP=DIR   leave the clips in DIR    FAST=1   optimised, no sanitizers
set -eu
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../../.." && pwd)
command -v ffmpeg >/dev/null && ffmpeg -hide_banner -encoders 2>/dev/null | grep -q libx264 || {
    echo "test-vpu-decode: SKIP, no FFmpeg with libx264"; exit 77; }
tmp=${KEEP:-$(mktemp -d)}; mkdir -p "$tmp"
[ -n "${KEEP:-}" ] || trap 'rm -rf "$tmp"' EXIT
flags='-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all'
[ -z "${FAST:-}" ] || flags=-O2
cc -std=gnu99 $flags -Wall -Wextra -I"$root/firmware/runner" -o "$tmp/vpu-check" \
    "$here/vpu-check.c" "$root/firmware/runner/vpu.c" -lpthread

# clip NAME SOURCE X264PARAMS [FFMPEG OPTIONS...]: encode it and write the reference pictures.
clip() {
    name=$1 source=$2 params=$3; shift 3
    ffmpeg -nostdin -loglevel error -y -f lavfi -i "$source" "$@" -pix_fmt yuv420p -c:v libx264 -profile:v baseline \
        -x264-params "threads=1:bframes=0:cabac=0:weightp=0:$params" -bsf:v h264_mp4toannexb -f h264 "$tmp/$name.264"
    ffmpeg -nostdin -loglevel error -y -threads 1 -i "$tmp/$name.264" -fps_mode passthrough -pix_fmt yuv420p -f rawvideo "$tmp/$name.yuv"
}
noise='noise=alls=60:allf=t+u'
clip plain    'testsrc2=s=176x144:d=2:r=15'                      'ref=1' &
clip refs4    'testsrc2=s=320x240:d=2:r=15,rotate=t/2'           'ref=4:slices=4:partitions=all:subme=7:me=umh' &
clip sharp    "testsrc2=s=176x144:d=1:r=10,$noise"               'qp=1' &
clip coarse   'mandelbrot=s=320x240:r=15,trim=duration=2'        'qp=51' &
clip deblock  'mandelbrot=s=176x144:r=15,trim=duration=2'        'qp=36:deblock=6,-6:slices=3' &
wait
clip chroma   'testsrc2=s=176x144:d=2:r=15,hue=h=t*90'           'qp=30:chroma-qp-offset=-9:deblock=-4,3' &
clip intra    "testsrc2=s=176x144:d=2:r=15,noise=alls=25:allf=t" 'constrained-intra=1:keyint=9:scenecut=60' &
clip edges    'testsrc2=s=352x288:d=2:r=15,crop=176:144:88+88*sin(4*t):72+72*cos(5*t)' 'ref=3:partitions=all:me=esa:merange=32' &
clip sliced   'testsrc2=s=320x240:d=1:r=15,rotate=t'             'threads=4:sliced-threads=1:qp=34' &
clip film     'mandelbrot=s=640x480:r=30,trim=duration=1'        'ref=2:slices=2:bitrate=1500' &
wait
fail=0
for y in "$tmp"/*.yuv; do
    name=$(basename "$y" .yuv)
    out=$("$tmp/vpu-check" "$tmp/$name.264" "$y" 2>&1) || fail=1
    printf '%-8s %s\n' "$name" "$out"
done
out=$("$tmp/vpu-check" -t "$tmp/refs4.264" "$tmp/refs4.yuv" 2>&1) || fail=1
printf '%-8s %s\n' thread "$out"
[ "$fail" = 0 ] && echo "test-vpu-decode: PASS" || { echo "test-vpu-decode: FAIL"; exit 1; }
