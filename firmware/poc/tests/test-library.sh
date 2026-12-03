#!/bin/sh
# Exercises podium-library on the workstation: the iPod database, the manifest,
# the drop folder it ingests and the tag tree of symlinks. Needs cc and
# python3 (for the tiny WAV fixtures); no player.
#
# Usage: sh firmware/poc/tests/test-library.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src="$here/../podium-library.c"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/music" "$tmp/disk" "$tmp/drop" "$tmp/views"

fail() { echo "FAIL: $*" >&2; exit 1; }

cc -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library" "$src" || fail "build failed"

python3 - "$tmp" <<'PY'
import math, os, struct, sys, wave
root = sys.argv[1]
def wav(path, hz):
    with wave.open(path, "wb") as w:
        w.setnchannels(1); w.setsampwidth(2); w.setframerate(44100)
        w.writeframes(b"".join(struct.pack("<h", int(5000 * math.sin(2 * math.pi * hz * i / 44100)))
                               for i in range(44100)))
wav(os.path.join(root, "music", "one.wav"), 440)
wav(os.path.join(root, "music", "two.wav"), 660)
wav(os.path.join(root, "drop", "three.wav"), 880)
PY

"$tmp/podium-library" --ingest "$tmp/drop" --views "$tmp/views" \
    "$tmp/disk" "$tmp/manifest" "$tmp/music" > "$tmp/out1.txt" || fail "first run failed"
grep -q "1 files added" "$tmp/out1.txt" || fail "the drop folder was not ingested"
grep -q "3 tracks" "$tmp/out1.txt" || fail "the library does not list three tracks"
[ -z "$(ls -A "$tmp/drop")" ] || fail "the drop folder still holds files"
[ -s "$tmp/disk/iPod_Control/iTunes/iTunesDB" ] || fail "no iTunesDB"
[ "$(wc -l < "$tmp/manifest" | tr -d ' ')" = 3 ] || fail "the manifest is not three lines"
[ "$(find "$tmp/views" -type l | wc -l | tr -d ' ')" = 6 ] || fail "the tag tree is not six links"
[ -L "$tmp/views/Genres/Unknown Genre/01 one.WAV" ] || fail "the tag tree does not link a track"

# A symlink in the view must reach the one copy of the file.
[ "$(cat "$tmp/views/Genres/Unknown Genre/01 one.WAV" 2>/dev/null | wc -c | tr -d ' ')" -gt 0 ] ||
    fail "the tag link does not resolve"

# Nothing changed: the builder must not rewrite the database, and the view
# stays as it is.
"$tmp/podium-library" --views "$tmp/views" "$tmp/disk" "$tmp/manifest" "$tmp/music" > "$tmp/out2.txt" ||
    fail "second run failed"
grep -q "unchanged" "$tmp/out2.txt" || fail "the second run rebuilt an unchanged library"

echo "test-library: ok"
