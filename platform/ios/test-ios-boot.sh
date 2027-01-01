#!/bin/sh
# Boots the real runner in-process through the iOS bridge on this Mac, with
# the interpreter. Frames and logs go to docs/evidence/2026-12-30-ios-duo/.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
root=$(cd "$here/../.." && pwd)
ev="$root/docs/evidence/2026-12-30-ios-duo"
work="$here/.build/boot-test"
bin="$here/.build/host/test-ios-boot"

VPOD_STORE_BUILD=0 sh "$here/build.sh" host
cc -O2 -Wall -I"$here/VpodIOS" "$here/test-ios-boot.c" "$here"/.build/host/*.o \
    -framework AudioToolbox -lz -o "$bin"
rm -rf "$work" "$ev"/host-*.png
mkdir -p "$work/music" "$ev"
trap 'rm -rf "$work"' EXIT

# Two seconds of silent 16-bit mono WAV; the uppercase suffix must be lowered.
python3 - "$work/music/Silence.WAV" <<'PY'
import sys, wave
w = wave.open(sys.argv[1], "wb")
w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
w.writeframes(b"\0\0" * 88200); w.close()
PY

rc=0
"$bin" "$here/.build/firmware" "$work" "$ev" "$work/music" >"$ev/host-boot.txt" 2>"$ev/host-runner.log" || rc=$?
sed -i '' -e 's/serial=[^ ]*/serial=redacted/' -e "s|$root/||" "$ev/host-runner.log"
cat "$ev/host-boot.txt"
grep 'cpu: host' "$ev/host-runner.log" || true
[ $rc = 0 ] || { tail -20 "$ev/host-runner.log"; exit $rc; }

grep -q 'cpu: host interpreter' "$ev/host-runner.log"
d="$work/drive"
[ -s "$d/iPod_Control/Device/Preferences" ]
cmp "$here/.build/firmware/reprise.bin" "$d/Reprise/Firmware/reprise.bin"
[ -f "$d/Reprise/Extensions/equalizer.rvx" ]
# mhbd + 0x30 is the hashing scheme: 1 means signed for the GUID.
python3 -c 'import sys; d=open(sys.argv[1],"rb").read(); sys.exit(d[:4] != b"mhbd" or d[0x30] != 1 or d.count("Silence.wav".encode("utf-16le")) != 1)' \
    "$d/iPod_Control/iTunes/iTunesDB"
shasum -a 256 "$bin" "$here/.build/host/runner.o" "$here/.build/firmware/"*.bin | sed "s|$root/||" >"$ev/host-sha256.txt"
echo "test-ios-boot: ok"
