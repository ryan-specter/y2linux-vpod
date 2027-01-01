#!/bin/sh
# audio-smoke: parity check module for audio playback, per host.
#
#   tools/parity/checks/audio-smoke.sh --host <id> --out <dir>
#
# Writes <out>/audio-smoke-<host>.json (tools/parity contract:
# {"check","host","status","detail","evidence","at"}); exit 0 pass/skip, 1 fail.
#
# macos   headless Classic runner + RepriseOS: Music > Songs plays the synced
#         fixtures (MP3 x2, AAC m4a, WAV), PCM from AUDIO_OUT=- measured
#         (RMS/peak/tone/frames per second, matched to the ffmpeg source
#         decode), Now Playing elapsed strip advances, guest volume keys
#         attenuate/restore, plus the native AudioToolbox AAC codec test
#         (44.1 kHz stereo, 22.05 kHz game music, mono).
# linux   Linux desktop host builds + self-test runs on this Mac (evidence),
#         but no Linux audio sink/guest playback exists here -> skip.
# others  skip with the reason (no runnable audio path on this Mac).
#
# Env: VPOD_PORT_ROOT (Mac port tree, default sibling vpod-port),
#      VPOD_AUDIO_RUNNER (runner-host binary override),
#      VPOD_AUDIO_KEEP=1 (keep scratch under /tmp for debugging).
set -u

here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/../../.." && pwd)

host=""
out=""
while [ $# -gt 0 ]; do
    case "$1" in
        --host) host=${2:-}; shift 2 ;;
        --host=*) host=${1#*=}; shift ;;
        --out) out=${2:-}; shift 2 ;;
        --out=*) out=${1#*=}; shift ;;
        --quick|--no-build) shift ;;
        -h|--help)
            sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'
            exit 0 ;;
        *)
            echo "audio-smoke: unknown argument: $1" >&2
            exit 2 ;;
    esac
done
if [ -z "$host" ] || [ -z "$out" ]; then
    echo "audio-smoke: --host <id> and --out <dir> are required" >&2
    exit 2
fi
mkdir -p "$out" || exit 2

emit() {
    python3 "$here/audio/emit.py" --check audio-smoke --host "$host" --out "$out" \
        --status "$1" --detail "$2" --evidence "${3:-}"
}

# The Mac port tree (platform/macos + the Mac runner build) is a sibling of the
# integration tree; allow an explicit override and a couple of common spots.
port=${VPOD_PORT_ROOT:-}
if [ -z "$port" ]; then
    for cand in "$root/../vpod-port" "$HOME/Documents/GitHub/vpod-port" "$root"; do
        if [ -f "$cand/platform/macos/vpod-drive-ctl" ]; then port=$cand; break; fi
    done
fi

case "$host" in
    macos)
        python3 "$here/audio/macos_check.py" --root "$root" --port "${port:-}" --out "$out"
        exit $? ;;
    linux)
        python3 "$here/audio/linux_check.py" --root "$root" --port "${port:-}" --out "$out"
        exit $? ;;
    iridium-y2)
        stamp=$(date -u +%Y-%m-%dT%H:%M:%SZ)
        if ssh -o BatchMode=yes -o ConnectTimeout=5 y2pod true >/dev/null 2>&1; then
            emit skip "Y2 reachable over SSH (y2pod) at $stamp, but audio playback on the device needs the device/microphone lane; not run from this Mac check"
        elif ssh -o BatchMode=yes -o ConnectTimeout=5 y2pod-usb true >/dev/null 2>&1; then
            emit skip "Y2 reachable over SSH (y2pod-usb) at $stamp, but audio playback on the device needs the device/microphone lane; not run from this Mac check"
        else
            emit skip "Y2 SSH unreachable at $stamp (y2pod 192.168.1.72 and y2pod-usb 10.42.0.1 timed out); skipped"
        fi
        exit 0 ;;
    windows)
        if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
            emit skip "Windows host cannot run on this macOS device; cross-compiler present but a build is not measured audio (needs a Windows runtime)"
        else
            emit skip "Windows host cannot run on this macOS device and no MinGW cross-compiler is installed; no measured audio path"
        fi
        exit 0 ;;
    android|ios)
        emit skip "$host host cannot run on this macOS device; no audio path measured here (needs the $host target's own runtime/host tests)"
        exit 0 ;;
    y2reborn-sdk|y1)
        emit skip "$host host is not runnable on this macOS device; no measured audio path here"
        exit 0 ;;
    *)
        emit skip "unknown host id '$host' (expected macos, linux, windows, android, ios, iridium-y2, y2reborn-sdk, y1)"
        exit 0 ;;
esac
