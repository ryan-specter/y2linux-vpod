#!/bin/sh
# Host test for iridium-library's snapshot marker. A changed database or an
# imported file advances the marker; an unchanged pass leaves it alone; a
# failed build advances it because it may have written a partial database.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
share="$tmp/share"
run="$tmp/run"
backup="$tmp/backup"
views="$tmp/views"
manifest="$tmp/library.manifest"
state="$tmp/library.tsv"
log="$tmp/library.log"
stamp="$tmp/sync.stamp"
mkdir -p "$share/iPod_Control/Music" "$share/Music" "$share/iPod_Control/iTunes"
printf 'old database\n' > "$share/iPod_Control/iTunes/iTunesDB"

# A stand-in builder: writes only when $WRITE_DB is set, and fails when
# $FAIL_BUILD is set. It records its arguments so the test knows it ran.
cat > "$tmp/podium-library" <<'FAKE'
#!/bin/sh
echo "$*" >> "$FAKE_LOG"
[ "${FAIL_BUILD:-0}" = 1 ] && exit 1
if [ "${WRITE_DB:-0}" = 1 ]; then
    printf 'new database\n' > "$FAKE_SHARE/iPod_Control/iTunes/iTunesDB"
fi
exit 0
FAKE
chmod +x "$tmp/podium-library"
export FAKE_LOG="$tmp/tool.log" FAKE_SHARE="$share"
export PODIUM_LIBRARY_BIN="$tmp/podium-library"
export IRIDIUM_SHARE="$share" IRIDIUM_RUN="$run" IRIDIUM_BACKUP="$backup"
export IRIDIUM_VIEWS="$views" IRIDIUM_MANIFEST="$manifest"
export IRIDIUM_LIBRARY_STATE="$state" IRIDIUM_LIBRARY_LOG="$log"
export IRIDIUM_SYNC_STAMP="$stamp"

run_sync() {
    WRITE_DB=${WRITE_DB:-0} FAIL_BUILD=${FAIL_BUILD:-0} \
        sh "$here/../iridium-library" sync >/dev/null 2>&1 || :
}

# 1. A changed database advances the marker.
WRITE_DB=1 FAIL_BUILD=0 run_sync
[ -f "$stamp" ] || { echo "FAIL: a changed database did not create the marker" >&2; exit 1; }

# 2. An unchanged pass leaves the marker's timestamp alone.
touch -d @100 "$stamp"
WRITE_DB=0 FAIL_BUILD=0 run_sync
[ "$(stat -c %Y "$stamp")" = 100 ] ||
    { echo "FAIL: an unchanged pass moved the marker" >&2; exit 1; }

# 3. A failed builder advances it: the database may be half written.
touch -d @100 "$stamp"
WRITE_DB=0 FAIL_BUILD=1 run_sync
[ "$(stat -c %Y "$stamp")" != 100 ] ||
    { echo "FAIL: a failed build left the old marker" >&2; exit 1; }

# 4. A lock left by a killed job does not block the next rebuild, and a video
#    dropped in Import is moved into the managed music folder.
mkdir -p "$share/Import"
printf 'clip' > "$share/Import/clip.mp4"
printf 'fork' > "$share/Import/._clip.mp4"
sh -c 'exit 0' &
dead=$!
wait "$dead" || :
mkdir -p "$run/library.lock"
echo "$dead" > "$run/library.lock/pid"
WRITE_DB=1 FAIL_BUILD=0 run_sync
[ ! -e "$run/library.lock" ] || { echo "FAIL: a stale lock was not cleared" >&2; exit 1; }
[ -f "$share/iPod_Control/Music/F00/clip.mp4" ] && [ ! -e "$share/Import/clip.mp4" ] &&
    [ -f "$share/Import/._clip.mp4" ] && [ ! -e "$share/iPod_Control/Music/F00/._clip.mp4" ] ||
    { echo "FAIL: a video dropped in Import was not imported, or a Finder fork was" >&2; exit 1; }

# 5. A live holder keeps its lock and makes the next sync skip.
sleep 30 &
live=$!
mkdir -p "$run/library.lock"
echo "$live" > "$run/library.lock/pid"
if WRITE_DB=0 FAIL_BUILD=0 sh "$here/../iridium-library" sync >/dev/null 2>&1; then
    echo "FAIL: a live lock holder was ignored" >&2; kill "$live" 2>/dev/null || :; exit 1
fi
[ -f "$run/library.lock/pid" ] || { echo "FAIL: a live lock was removed" >&2; kill "$live" 2>/dev/null || :; exit 1; }
kill "$live" 2>/dev/null || :
wait "$live" 2>/dev/null || :
rm -rf "$run/library.lock"

echo "test-library-stamp: ok"
