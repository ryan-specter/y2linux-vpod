#!/bin/sh
# Exercises podium-youtube without a network or an account: a stand-in yt-dlp
# prints two entries and writes one file per id, honouring --download-archive
# the way the real tool does. Checks the sign-in file, listing, sync, the
# duplicate guard, saved playlists, a list with a song that fails and the status
# line.
#
# Usage: sh firmware/poc/tests/test-youtube.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tool="$here/../podium-youtube"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/bin" "$tmp/base" "$tmp/dest"

fail() { echo "FAIL: $*" >&2; exit 1; }

cat > "$tmp/bin/yt-dlp" <<'FAKE'
#!/bin/sh
# Stand-in for yt-dlp: --flat-playlist/--simulate print two entries; a
# download creates a file per id and records it in --download-archive. FAIL_ID
# is a song that cannot be had: the others still come, and the status is 1.
flat=0; archive=; out=; url=
while [ $# -gt 0 ]; do
    case $1 in
    --flat-playlist|--simulate) flat=1; shift ;;
    --download-archive) archive=$2; shift 2 ;;
    -o) out=$2; shift 2 ;;
    --print|--cookies|--audio-format|--audio-quality|--format|-f|--playlist-end|--retries|--fragment-retries) shift 2 ;;
    --*) shift ;;
    *) url=$1; shift ;;
    esac
done
if [ "$flat" = 1 ]; then
    printf 'abc123\tSong One\ndef456\tSong Two\n'
    exit 0
fi
cat > /dev/null     # a tool that reads its input must not eat the list of playlists
rc=0
case $url in
*watch?v=*) ids=$(printf '%s' "$url" | sed 's/.*watch?v=//; s/[^A-Za-z0-9_-].*//');;
*list=*) ids="abc123 def456";;
*) ids=abc123;;
esac
for id in $ids; do
    if [ -n "$archive" ] && [ -f "$archive" ] && grep -q " $id\$" "$archive"; then
        continue
    fi
    [ "$id" != "${FAIL_ID:-}" ] || { rc=1; continue; }
    name=$(printf '%s' "$out" | sed "s/%(title)s/Song/; s/%(id)s/$id/; s/%(ext)s/m4a/")
    mkdir -p "$(dirname "$name")"
    : > "$name"
    [ -n "$archive" ] && printf 'youtube %s\n' "$id" >> "$archive"
done
exit "$rc"
FAKE
chmod +x "$tmp/bin/yt-dlp"

export PATH="$tmp/bin:$PATH"
export PODIUM_YOUTUBE_DIR="$tmp/base"
export PODIUM_YOUTUBE_DEST="$tmp/dest"
export PODIUM_DISK_DIR="$tmp/disk"
export PODIUM_VIEWS="$tmp/views"
export PODIUM_MANIFEST="$tmp/library.manifest"
export PODIUM_SYNC_STAMP="$tmp/sync.stamp"
export PODIUM_LIBRARY_BIN="$tmp/podium-library"
mkdir -p "$tmp/disk/iPod_Control/iTunes" "$tmp/views"
cat > "$tmp/podium-library" <<'LIB'
#!/bin/sh
[ "${FAIL_LIBRARY:-0}" = 1 ] && exit 1
echo "$*" > "$LIBRARY_LOG"
exit 0
LIB
chmod +x "$tmp/podium-library"
export LIBRARY_LOG="$tmp/library.args"

# 1. Without a sign-in the tool still lists and downloads public material.
"$tool" list "https://www.youtube.com/playlist?list=PL1" > "$tmp/list.txt" ||
    fail "list exited non-zero"
grep -q "abc123" "$tmp/list.txt" || fail "list did not print the entries"

"$tool" sync "https://www.youtube.com/playlist?list=PL1" > "$tmp/sync1.txt" ||
    fail "first sync exited non-zero"
[ "$(ls "$tmp/dest" | wc -l | tr -d ' ')" = 2 ] || fail "first sync did not fetch two files"
[ "$(wc -l < "$tmp/base/youtube-archive.txt" | tr -d ' ')" = 2 ] || fail "archive is not two lines"

# 2. A second run must not download the same tracks again.
"$tool" sync "https://www.youtube.com/playlist?list=PL1" > "$tmp/sync2.txt" ||
    fail "second sync exited non-zero"
grep -q "0 new tracks" "$tmp/sync2.txt" || fail "second sync downloaded again"

# 3. A cookies.txt with YouTube entries is accepted and kept private.
printf '# Netscape HTTP Cookie File\n.youtube.com\tTRUE\t/\tTRUE\t0\tSID\tsecret\n' > "$tmp/cookies.txt"
"$tool" cookies "$tmp/cookies.txt" > /dev/null || fail "cookies rejected"
[ "$(stat -c %a "$tmp/base/youtube-cookies.txt" 2>/dev/null || stat -f %Lp "$tmp/base/youtube-cookies.txt")" = 600 ] ||
    fail "cookies are not mode 0600"
grep -q "the cookies file is" "$tmp/base/logs/youtube.log" || fail "no log line for the sign-in"

# 4. A file that is not a YouTube cookies.txt is refused.
printf 'example.com\tTRUE\t/\tTRUE\t0\tA\tb\n' > "$tmp/other.txt"
if "$tool" cookies "$tmp/other.txt" > /dev/null 2>&1; then
    fail "a non-YouTube cookies file was accepted"
fi

# 5. Saved playlists: add, list, sync by name.
"$tool" saved add liked "https://www.youtube.com/playlist?list=PL2" > /dev/null ||
    fail "saved add failed"
"$tool" saved list | grep -q "liked" || fail "saved list does not show the playlist"
"$tool" sync-saved liked > "$tmp/saved.txt" || fail "sync-saved failed"
[ "$(ls "$tmp/dest" | wc -l | tr -d ' ')" = 2 ] || fail "sync-saved fetched unexpected files"

# 6. --rebuild goes through the direct folder writer when no vPod helper is
# present, and advances the snapshot marker. A failed writer reports failure.
"$tool" sync --rebuild "https://www.youtube.com/playlist?list=PL1" > "$tmp/rebuild.txt" ||
    fail "rebuild exited non-zero with a working library tool"
[ -f "$tmp/sync.stamp" ] || fail "rebuild did not advance the sync marker"
[ -s "$tmp/library.args" ] || fail "the library tool was not called"
if FAIL_LIBRARY=1 "$tool" sync --rebuild "https://www.youtube.com/playlist?list=PL1" >/dev/null 2>&1; then
    fail "a failed library rebuild reported success"
fi

# 7. A song that fails: the rest of the list and the lists after it still come,
# the library gets them, the status says that something is missing, and the next
# run fetches it.
watch="https://www.youtube.com/watch?v="
rm -f "$tmp/library.args"
FAIL_ID=bad999 "$tool" sync --rebuild "${watch}new111" "${watch}bad999" "${watch}new222" \
    > "$tmp/part.txt" 2>&1 </dev/null && fail "a missing song reported success"
[ -f "$tmp/dest/Song [new111].m4a" ] && [ -f "$tmp/dest/Song [new222].m4a" ] ||
    fail "a song that fails stopped the others"
[ -s "$tmp/library.args" ] || fail "the library did not get the songs that came"
grep -q "next sync tries the rest" "$tmp/part.txt" || fail "it does not say what is missing"
"$tool" sync "${watch}bad999" > /dev/null </dev/null || fail "the missing song was not tried again"
[ -f "$tmp/dest/Song [bad999].m4a" ] || fail "the missing song did not come the second time"

"$tool" saved add second "${watch}new333" > /dev/null
rm -f "$tmp/library.args" "$tmp/base/youtube-archive.txt"
FAIL_ID=abc123 "$tool" sync-saved > "$tmp/part.txt" 2>&1 </dev/null && fail "sync-saved reported success"
[ -f "$tmp/dest/Song [new333].m4a" ] || fail "a song that fails stopped the next playlist"
[ -s "$tmp/library.args" ] || fail "sync-saved did not update the library"

# 8. Status names the tools and the sign-in.
"$tool" status > "$tmp/status.txt" || fail "status failed"
grep -q "signed in" "$tmp/status.txt" || fail "status does not report the sign-in"
grep -q "yt-dlp:" "$tmp/status.txt" || fail "status does not report yt-dlp"

echo "test-youtube: ok"
