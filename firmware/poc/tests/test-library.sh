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
[ "$(find "$tmp/views" -type l | wc -l | tr -d ' ')" = 17 ] || fail "the tag tree is not seventeen links"
[ -n "$(find "$tmp/views/Genres" -type l -name '* one.WAV' 2>/dev/null | head -n 1)" ] ||
    fail "the tag tree does not link a track"
[ -n "$(find "$tmp/views/Albums" -type l -name '* one.WAV' 2>/dev/null | head -n 1)" ] ||
    fail "the Albums view does not link a track"
[ -L "$tmp/views/Album Artists/Unknown Artist/Unknown Album/01 synced.WAV" ] ||
    fail "the Album Artists view does not link a track"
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

# With the iPod's GUID the database is signed for it: no computer accepts
# another. The signature is what the separate signer makes of the same file.
db="$tmp/disk/iPod_Control/iTunes/iTunesDB"
guid=000A270000C0FFEE
run() { "$tmp/podium-library" --guid $guid "$tmp/disk" "$tmp/manifest" "$tmp/music" "$tmp/disk/iPod_Control/Music"; }
first=$(find "$tmp/music" -type f | head -n 1)
cp "$first" "$tmp/music/signed ${first##*/}"
run > "$tmp/out3.txt" || fail "the signed run failed"
grep -q "5 tracks" "$tmp/out3.txt" || fail "the signed library does not list five tracks: $(cat "$tmp/out3.txt")"
cp "$db" "$tmp/signed.db"
python3 "$here/../sign-db.py" "$tmp/signed.db" --guid=$guid > /dev/null || fail "the separate signer failed"
cmp -s "$db" "$tmp/signed.db" || fail "the database is not signed for the iPod"
[ "$(od -An -tu1 -j16 -N1 "$db" | tr -d ' ')" = 48 ] || fail "the database is not version 0x30"

# It is still ours, so the next new song joins it. Finder's own database, with
# its longer header, is left as it is.
cp "$first" "$tmp/music/next ${first##*/}"
run > "$tmp/out4.txt" || fail "the run after a signed one failed"
grep -q "6 tracks" "$tmp/out4.txt" || fail "a new song did not join the signed database: $(cat "$tmp/out4.txt")"
printf '\364' | dd of="$db" bs=1 seek=4 conv=notrunc 2>/dev/null
cp "$db" "$tmp/finder.db"
cp "$first" "$tmp/music/late ${first##*/}"
# A native-labelled database whose layout cannot take the waiting songs is
# never overwritten: the pass fails so the watcher comes back to it.
rc=0
run > "$tmp/out5.txt" 2> "$tmp/out5.err" || rc=$?
[ "$rc" -eq 1 ] || fail "the run over a computer's database returned $rc, not 1"
grep -q "6 player song(s) wait" "$tmp/out5.err" ||
    fail "the failed merge did not say why: $(cat "$tmp/out5.err")"
cmp -s "$db" "$tmp/finder.db" || fail "a computer's database was overwritten"

# A dropped file whose name and first numbered name are both taken gets a third.
mkdir "$tmp/clash"
echo a > "$tmp/clash/x.wav"; echo b > "$tmp/clash/1-x.wav"; echo c > "$tmp/drop/x.wav"
"$tmp/podium-library" --ingest "$tmp/drop" "$tmp/disk" "$tmp/manifest" "$tmp/clash" > /dev/null 2>&1 || :
[ "$(cat "$tmp/clash/1-x.wav")" = b ] && [ "$(cat "$tmp/clash/2-x.wav")" = c ] ||
    fail "ingesting a file replaced another one"

echo "test-library: ok"
