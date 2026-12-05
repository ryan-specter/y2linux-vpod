#!/bin/sh
# test-library-service: the desktop/MTP library service must build the same
# database the runtime does, from the three shared music folders.
#
# Why: the service used to call the builder without a music root and with two
# options the builder did not accept, so every scheduled scan failed while
# looking healthy. This test runs the real script with a temporary mount and
# checks the database, the manifest and the separate iTunes-managed view.
#
# Usage: sh firmware/poc/tests/test-library-service.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library" "$here/../podium-library.c" \
    || fail "builder did not compile"

# A real WAV in each half of the library: the free-range Music folder and the
# iTunes-managed iPod_Control/Music folder.
python3 - "$tmp" <<'PY'
import math, os, struct, sys, wave
root = sys.argv[1]
def wav(path, hz):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
                               for i in range(4410)))
wav(os.path.join(root, "mnt", "Music", "user.wav"), 440)
wav(os.path.join(root, "mnt", "iPod_Control", "Music", "F00", "synced.wav"), 660)
PY

mkdir -p "$tmp/run" "$tmp/views"
IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
PODIUM_LIBRARY_BIN="$tmp/podium-library" \
    sh "$here/../iridium-library" sync || fail "the service sync failed"

[ -s "$tmp/mnt/iPod_Control/iTunes/iTunesDB" ] || fail "no iTunesDB was written"
[ -f "$tmp/sync.stamp" ] || fail "the database write did not advance the snapshot marker"
[ "$(wc -l < "$tmp/manifest" | tr -d ' ')" = 2 ] || fail "the manifest is not two lines"
[ -n "$(find "$tmp/views/Synced from iTunes" -type l 2>/dev/null | head -n 1)" ] \
    || fail "the iTunes-managed file has no view"
grep -q "usage:" "$tmp/log" && fail "the builder rejected the service's arguments"
grep -q "library updated: 2 files" "$tmp/log" || fail "the service did not report the scan"

echo "test-library-service: ok"
