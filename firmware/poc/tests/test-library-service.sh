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

cc $arm_flags -D_FILE_OFFSET_BITS=64 -std=gnu99 -O2 -Wall -Wextra -o "$tmp/podium-library" "$here/../podium-library.c" \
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
wav(os.path.join(root, "mnt", "Import", "dropped.wav"), 550)
wav(os.path.join(root, "mnt", "iPod_Control", "Music", "F00", "synced.wav"), 660)
PY

mkdir -p "$tmp/run" "$tmp/views"
IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
PODIUM_LIBRARY_BIN="$tmp/podium-library" \
    sh "$here/../iridium-library" sync || fail "the service sync failed"

[ -f "$tmp/mnt/Music/Imported/dropped.wav" ] || fail "import drop did not move to Music/Imported/"
[ -f "$tmp/mnt/.iridium-originals/Music/Imported/dropped.wav" ] || fail "imported file was not vaulted"
[ ! -e "$tmp/mnt/.iridium-originals/Music/user.wav" ] || fail "music copied from a computer was vaulted"
[ ! -e "$tmp/mnt/Import/dropped.wav" ] || fail "import drop left source file behind"
[ -s "$tmp/mnt/iPod_Control/iTunes/iTunesDB" ] || fail "no iTunesDB was written"
# RepriseOS Folder Sync rejects an mhbd header shorter than 0x6c.
python3 - "$tmp/mnt/iPod_Control/iTunes/iTunesDB" <<'PY'
import struct, sys
b = open(sys.argv[1], "rb").read()
assert b[:4] == b"mhbd" and struct.unpack_from("<I", b, 4)[0] >= 0x6c, "mhbd header too short"
assert struct.unpack_from("<I", b, 8)[0] == len(b), "mhbd total size wrong"
assert b[0x58:0x6c] == b"\0" * 20, "builder DB must be unsigned"
PY
[ -f "$tmp/sync.stamp" ] || fail "the database write did not advance the snapshot marker"
[ "$(wc -l < "$tmp/manifest" | tr -d ' ')" = 3 ] || fail "the manifest is not three lines"
[ -n "$(find "$tmp/views/Synced from iTunes" -type l 2>/dev/null | head -n 1)" ] \
    || fail "the iTunes-managed file has no view"
grep -q "usage:" "$tmp/log" && fail "the builder rejected the service's arguments"
grep -q "library updated: 3 files" "$tmp/log" || fail "the service did not report the scan"
grep -q "imported dropped.wav -> Music/Imported" "$tmp/log" || fail "import log did not record Music/Imported"

# A signed iTunesDB from iTunes/libgpod must survive a scheduled scan. The
# builder used to replace it with its bare 0x0d database, which a Classic
# shows as "No Music". This one has no layout the merge can add to, so the
# pass must fail, keep the file byte-for-byte and leave the retry mark off.
python3 - "$tmp/mnt/iPod_Control/iTunes/iTunesDB" <<'PY'
import struct, sys
h = bytearray(0x68)
h[:4] = b"mhbd"
struct.pack_into("<I", h, 0x04, 0x68)
struct.pack_into("<I", h, 0x08, 0x68)
struct.pack_into("<I", h, 0x10, 0x75)
open(sys.argv[1], "wb").write(h)
PY
cp "$tmp/mnt/iPod_Control/iTunes/iTunesDB" "$tmp/native.db"
rm -f "$tmp/manifest.sig"
rc=0
out=$(IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
PODIUM_LIBRARY_BIN="$tmp/podium-library" \
    sh "$here/../iridium-library" sync 2>&1) || rc=$?
[ "$rc" -eq 1 ] || fail "the native-DB scan returned $rc, not 1"
cmp "$tmp/native.db" "$tmp/mnt/iPod_Control/iTunes/iTunesDB" \
    || fail "the scan replaced a native iTunesDB"
grep -q "player song(s) wait for a good one\|cannot merge into this native iTunesDB layout" "$tmp/log" \
    || fail "the native-DB guard did not run: $(tail -n 4 "$tmp/log")"
grep -q "library update failed" "$tmp/log" || fail "the failed scan was not logged"
[ -s "$tmp/manifest.sig" ] && fail "a finished marker stayed after a failed merge"
# Take the waiting songs, the vault and the native fixture away: the passes
# below need a database the builder can add new player songs to.
rm -rf "$tmp/mnt/Music/user.wav" "$tmp/mnt/Music/Imported/dropped.wav" "$tmp/mnt/.iridium-originals"
rm -f "$tmp/mnt/iPod_Control/iTunes/iTunesDB" "$tmp/manifest.sig"
"$tmp/podium-library" --force --views "$tmp/views" "$tmp/mnt" "$tmp/manifest" \
    "$tmp/mnt/Music" "$tmp/mnt/Audiobooks" "$tmp/mnt/iPod_Control/Music" >/dev/null \
    || fail "the fresh empty library build failed"

# A guest holds the volume: the service must report a skipped scan, not a
# rebuild. The menu page shows this line and its non-zero status instead of
# claiming the database is current.
# This fixture needs Linux's pidof and a process whose name is runner-y2, so
# it runs on the player and its CI, not on a developer Mac.
if [ "$(uname -s)" = Linux ]; then
    # Host fixture: the player's /bin/sleep is BusyBox, so a live guest
    # fixture must be a static ARM binary named runner-y2.
    cp /bin/sleep "$tmp/runner-y2"
    "$tmp/runner-y2" 30 &
    guest=$!
    sleep 0.1
    rc=0
    out=$(IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
          IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
          IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
          IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
          PODIUM_LIBRARY_BIN="$tmp/podium-library" \
          sh "$here/../iridium-library" sync 2>&1) || rc=$?
    kill "$guest" 2>/dev/null || :
    wait "$guest" 2>/dev/null || :
    [ "$rc" -ne 0 ] || fail "a running guest was reported as a successful scan"
    case "$out" in
        *"scan skipped: the iPod system is running; stop it to rebuild the library"*) ;;
        *) fail "the guest skip was not reported: $out" ;;
    esac
fi

# A builder failure must reach the page as its own line and a non-zero
# status, not as the guest-stop advice.
rc=0
out=$(IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
      IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
      IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
      IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
      PODIUM_LIBRARY_BIN=false \
      sh "$here/../iridium-library" sync 2>&1) || rc=$?
[ "$rc" -eq 1 ] || fail "a builder failure returned $rc, not 1"
case "$out" in
    *"library update failed: the iTunesDB build did not finish"*) ;;
    *) fail "the builder failure was not reported: $out" ;;
esac

# A pass over an unchanged library adds no backup: the watcher comes by every
# five seconds and would push every older version out within half a minute.
service() {
    tool=$1; shift
    IRIDIUM_SHARE="$tmp/mnt" IRIDIUM_VIEWS="$tmp/views" \
    IRIDIUM_MANIFEST="$tmp/manifest" IRIDIUM_LIBRARY_STATE="$tmp/state" \
    IRIDIUM_BACKUP="$tmp/backup" IRIDIUM_RUN="$tmp/run" \
    IRIDIUM_LIBRARY_LOG="$tmp/log" IRIDIUM_SYNC_STAMP="$tmp/sync.stamp" \
    PODIUM_STATE_FILE="$tmp/usb.disk" PODIUM_LIBRARY_BIN="$tool" sh "$here/../iridium-library" "$@"
}
rm -rf "$tmp/backup"
service "$tmp/podium-library" sync >/dev/null
service "$tmp/podium-library" sync >/dev/null
[ "$(ls "$tmp/backup" | wc -l | tr -d ' ')" = 1 ] || fail "unchanged passes added backups: $(ls "$tmp/backup")"

# It leaves no line in the log either, and a builder's progress goes to the
# page that asked for the pass, not into the log.
lines=$(wc -l < "$tmp/log")
service "$tmp/podium-library" sync >/dev/null
[ "$(wc -l < "$tmp/log")" = "$lines" ] || fail "an unchanged pass wrote to the log: $(tail -n 2 "$tmp/log")"
printf '#!/bin/sh\necho "@progress 40 Adding album artwork"\necho "4 tracks"\n' > "$tmp/talks"
chmod 755 "$tmp/talks"
service "$tmp/talks" sync > "$tmp/page"
grep -q "^@progress 40 Adding album artwork" "$tmp/page" || fail "the progress did not reach the page"
grep -q "^4 tracks" "$tmp/log" || fail "the builder's own line is not in the log"
grep -q "@progress" "$tmp/log" && fail "progress lines went into the log"

# (The stop finds its watcher through /proc, so this part runs on Linux only.)
if [ -d /proc/self ]; then
# Stopping the watcher in the middle of a pass lets the pass finish, removes
# its lock and leaves no process behind.
printf '#!/bin/sh\necho start >> "%s/pass"\nsleep 2\necho end >> "%s/pass"\n' "$tmp" "$tmp" > "$tmp/slow"
chmod 755 "$tmp/slow"
service "$tmp/slow" watch >/dev/null 2>&1 &
watcher=$!
n=0; until [ -s "$tmp/pass" ] || [ "$n" -ge 50 ]; do sleep 0.1; n=$((n + 1)); done
service "$tmp/slow" stop
[ "$(tail -n 1 "$tmp/pass")" = end ] || fail "the stop cut a pass off"
[ ! -e "$tmp/run/library.lock" ] || fail "the stopped watcher left its lock"
kill -0 "$watcher" 2>/dev/null && fail "the watcher still runs"
fi

# Iridium's YouTube Music page: its songs and playlists wait in the queue, and
# "put" moves them to the card without touching the library.
queue="$tmp/yt/ytmusic/song.page"
page() {
    IRIDIUM_YT_STATE_DIR="$tmp/yt" IRIDIUM_EXPERIENCE="$tmp/experience" \
        service "$tmp/podium-library" "$@"
}
mkdir -p "$queue"
echo one > "$queue/One.m4a"
echo two > "$queue/Two.m4a"
echo half > "$queue/Three.m4a.part"
printf '#EXTM3U\n#PLAYLIST:Road\n#EXTINF:1,One\n#IRIDIUM-ID:1\n/Music/YTMusic/One.m4a\n#EXTINF:2,Two\n#IRIDIUM-ID:2\n/Music/YTMusic/Two.m4a\n#EXTINF:3,Mine\n/Music/gone.mp3\n' \
    > "$queue/Road.m3u8"
cp "$queue/Road.m3u8" "$tmp/road"
before=$(cksum < "$tmp/mnt/iPod_Control/iTunes/iTunesDB")
page put > "$tmp/page" || fail "put returned an error: $(cat "$tmp/page")"
[ "$(cat "$tmp/mnt/Music/YTMusic/One.m4a" "$tmp/mnt/Music/YTMusic/Two.m4a")" = "$(printf 'one\ntwo')" ] ||
    fail "put did not bring the songs"
cmp "$tmp/road" "$tmp/mnt/Playlists/Road.m3u8" || fail "put did not bring the playlist"
[ "$(ls "$queue")" = Three.m4a.part ] || fail "put left something behind or took half a file: $(ls "$queue")"
[ "$(cksum < "$tmp/mnt/iPod_Control/iTunes/iTunesDB")" = "$before" ] || fail "put changed the library"

# "saved" gives that playlist without the song whose file is gone. The entry that
# YouTube Music did not write stays, whatever became of its file.
rm "$tmp/mnt/Music/YTMusic/One.m4a"
page saved Road.m3u8 > "$tmp/page"
sed '3,5d' "$tmp/road" | cmp - "$tmp/page" || fail "saved kept the missing song or lost another: $(cat "$tmp/page")"
[ -z "$(page saved None.m3u8)" ] || fail "saved invented a playlist"

# A computer has the card: the songs wait, and the page can say why.
echo four > "$queue/Four.m4a"
touch "$tmp/usb.disk"
rc=0; page put > "$tmp/page" || rc=$?
rm "$tmp/usb.disk"
[ "$rc" = 4 ] && grep -q "^error	Your computer is using this iPod" "$tmp/page" && [ -s "$queue/Four.m4a" ] ||
    fail "put wrote to a card that a computer has ($rc)"

# "add" ends in the library, but not on a package that only starts Rockbox.
echo single=rockbox:podbox > "$tmp/experience"
page add > "$tmp/page" || fail "add failed for Rockbox: $(cat "$tmp/page")"
[ -s "$tmp/mnt/Music/YTMusic/Four.m4a" ] || fail "add did not bring the song for Rockbox"
grep -q "library updated" "$tmp/page" && fail "add made an iPod library on a Rockbox package"
echo single=reprise > "$tmp/experience"
page add > "$tmp/page" || fail "add failed: $(cat "$tmp/page")"
grep -q "library updated" "$tmp/page" || fail "add did not update the library"

echo "test-library-service: ok"
