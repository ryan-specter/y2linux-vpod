#!/bin/sh
# One writer for the vPod library: a live runner or a USB export blocks a
# rebuild; the front end may ask for one after the runner has stopped.
#
# Usage: sh firmware/poc/tests/test-library-owner.sh
set -eu
# 32-bit ARMv7 hosts (the Y1/Y2): build with the product runner's Cortex-A7
# NEON/VFPv4 flags; tests also use 64-bit file offsets like the product build.
arm_flags=""
case $(uname -m) in
    armv7*|armv8l) arm_flags="-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -marm" ;;
esac

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

[ "$(uname -s)" = Linux ] || { echo "test-library-owner: skip (Linux pidof)"; exit 0; }

mkdir -p "$tmp/bin" "$tmp/mnt/iPod_Control/Music" "$tmp/mnt/Music" \
         "$tmp/mnt/iPod_Control/iTunes" "$tmp/run" "$tmp/views" "$tmp/yt"
printf '#!/bin/sh\nexit 0\n' > "$tmp/podium-library"
chmod +x "$tmp/podium-library"
cat > "$tmp/bin/pidof" <<'EOF'
#!/bin/sh
case "${1:-}" in
runner-y2) [ -f "$OWNER_RUNNER" ] && { echo 11; exit 0; }; exit 1 ;;
podium-emulator) [ -f "$OWNER_EMU" ] && { echo 12; exit 0; }; exit 1 ;;
esac
exit 1
EOF
chmod +x "$tmp/bin/pidof"

sync() {
    PATH="$tmp/bin:$PATH" \
    OWNER_RUNNER="$tmp/runner" OWNER_EMU="$tmp/emu" \
    IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
    IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
    IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
    IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/stamp" \
    IRIDIUM_YT_STATE_DIR="$tmp/yt" PODIUM_LIBRARY_BIN="$tmp/podium-library" \
    PODIUM_STATE_FILE="$tmp/usb.disk" \
    sh "$here/../iridium-library" sync
}

# A live runner owns the disk, even if the caller says the guest stopped.
: > "$tmp/runner"
rc=0
out=$(IRIDIUM_LIBRARY_GUEST_STOPPED=1 sync 2>&1) || rc=$?
[ "$rc" -eq 4 ] || fail "a live runner returned $rc, not 4"
case "$out" in
    *"scan skipped: the iPod system is running"*) ;;
    *) fail "a live runner was not refused: $out" ;;
esac
rm -f "$tmp/runner"

# USB disk mode owns the disk.
: > "$tmp/usb.disk"
rc=0
out=$(sync 2>&1) || rc=$?
[ "$rc" -eq 4 ] || fail "USB disk mode returned $rc, not 4"
rm -f "$tmp/usb.disk"

# The selector still running is not a writer once the runner has gone, but
# only the caller that stopped the guest may say so.
: > "$tmp/emu"
rc=0
out=$(sync 2>&1) || rc=$?
[ "$rc" -eq 4 ] || fail "an emulator without the stopped flag returned $rc, not 4"
IRIDIUM_LIBRARY_GUEST_STOPPED=1 sync >/dev/null ||
    fail "the stopped-guest flag did not allow a rebuild"
rm -f "$tmp/emu"

# --contains is how a queued song is acknowledged: only an indexed path counts.
cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library.bin" "$here/../podium-library.c" \
    || fail "builder did not compile"
python3 - "$tmp/mnt" <<'PY'
import math, os, struct, sys, wave
root = sys.argv[1]
path = os.path.join(root, "Music", "YTMusic", "queued.wav")
os.makedirs(os.path.dirname(path), exist_ok=True)
with wave.open(path, "wb") as w:
    w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
    w.writeframes(b"".join(struct.pack("<h", int(4000 * math.sin(2 * math.pi * 330 * i / 44100)))
                           for i in range(2205)))
PY
"$tmp/podium-library.bin" --in-place --views "$tmp/views" --state "$tmp/state" \
    "$tmp/mnt" "$tmp/manifest" "$tmp/mnt/Music" "$tmp/mnt/iPod_Control/Music" >/dev/null \
    || fail "builder did not index the queued song"
"$tmp/podium-library.bin" --contains "$tmp/mnt/iPod_Control/iTunes/iTunesDB" \
    ":Music:YTMusic:queued.wav" || fail "an indexed song was not reported present"
if "$tmp/podium-library.bin" --contains "$tmp/mnt/iPod_Control/iTunes/iTunesDB" \
    ":Music:YTMusic:missing.wav"; then
    fail "a missing song was reported present"
fi

echo "test-library-owner: ok"
