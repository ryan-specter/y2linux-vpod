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
# A file the retail software or a sync tool wrote into the iPod-managed half
# of the volume. It must be listed in place and get the separate view.
os.makedirs(os.path.join(root, "disk", "iPod_Control", "Music", "F00"))
wav(os.path.join(root, "disk", "iPod_Control", "Music", "F00", "synced.wav"), 550)
PY

# The library service calls the builder with these two options; they must be
# accepted, not treated as unknown. --state is compatibility only.
"$tmp/podium-library" --ingest "$tmp/drop" --views "$tmp/views" --in-place \
    --state "$tmp/state" "$tmp/disk" "$tmp/manifest" "$tmp/music" \
    "$tmp/disk/iPod_Control/Music" > "$tmp/out1.txt" || fail "first run failed"
grep -q "1 files added" "$tmp/out1.txt" || fail "the drop folder was not ingested"
grep -q "4 tracks" "$tmp/out1.txt" || fail "the library does not list four tracks"
[ -z "$(ls -A "$tmp/drop")" ] || fail "the drop folder still holds files"
[ -s "$tmp/disk/iPod_Control/iTunes/iTunesDB" ] || fail "no iTunesDB"
[ "$(wc -l < "$tmp/manifest" | tr -d ' ')" = 4 ] || fail "the manifest is not four lines"
[ "$(find "$tmp/views" -type l | wc -l | tr -d ' ')" = 9 ] || fail "the tag tree is not nine links"
[ -n "$(find "$tmp/views/Genres" -type l -name '* one.WAV' 2>/dev/null | head -n 1)" ] ||
    fail "the tag tree does not link a track"
[ -L "$tmp/views/Synced from iTunes/Unknown Artist/Unknown Album/01 synced.WAV" ] ||
    fail "the iTunes-managed files have no separate view"

# A symlink in the view must reach the one copy of the file.
link=$(find "$tmp/views/Genres" -type l -name '* one.WAV' 2>/dev/null | head -n 1)
[ -n "$link" ] && [ "$(cat "$link" 2>/dev/null | wc -c | tr -d ' ')" -gt 0 ] ||
    fail "the tag link does not resolve"

# Nothing changed: the builder must not rewrite the database, and the view
# stays as it is.
"$tmp/podium-library" --views "$tmp/views" "$tmp/disk" "$tmp/manifest" "$tmp/music" \
    "$tmp/disk/iPod_Control/Music" > "$tmp/out2.txt" || fail "second run failed"
grep -q "unchanged" "$tmp/out2.txt" || fail "the second run rebuilt an unchanged library"

echo "test-library: ok"
