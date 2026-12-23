#!/bin/sh
# test-rbupdate-ipod6g: iridium-rbupdate ipod6g writes rb/ipod6g/rockbox.bin
# and .rockbox-ipod6g on the drive from a zip archive, and restores
# .rockbox-ipod6g offline from /data/podium/disk with --from-disk.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

python3 - "$tmp/rb.zip" <<'PY'
import sys, zipfile
with zipfile.ZipFile(sys.argv[1], "w") as z:
    z.writestr(".rockbox/rockbox.ipod", b"\x01\x02\x03\x04\x05\x06\x07\x08PAYLOAD-RB6G")
    z.writestr(".rockbox/config.cfg", "volume: 0\n")
PY
mkdir -p "$tmp/rb" "$tmp/mnt"
IRIDIUM_RB_URL="file://$tmp/rb.zip" IRIDIUM_RB_DIR="$tmp/rb" \
IRIDIUM_RB_MOUNT="$tmp/mnt" IRIDIUM_FETCH="$here/../iridium-fetch" sh "$here/../iridium-rbupdate" ipod6g > "$tmp/out" 2>&1 ||
    { cat "$tmp/out"; fail "rbupdate ipod6g failed"; }
grep -q "updated ipod6g" "$tmp/out" || { cat "$tmp/out"; fail "no updated ipod6g line"; }
[ "$(cat "$tmp/rb/ipod6g/rockbox.bin")" = "PAYLOAD-RB6G" ] || fail "rockbox.bin header not stripped"
[ -s "$tmp/mnt/.rockbox-ipod6g/rockbox.ipod" ] || fail ".rockbox-ipod6g not copied"
[ -s "$tmp/mnt/.rockbox-ipod6g/config.cfg" ] || fail "config.cfg not copied"
[ ! -e "$tmp/rb/rockbox.bin" ] || fail "6G build touched default folder"

# --from-disk restores the folder without a download and leaves the card's
# other files alone; an existing folder is never overwritten.
mkdir -p "$tmp/disk/.rockbox-ipod6g/rocks" "$tmp/mnt2"
cp -a "$tmp/mnt/.rockbox-ipod6g/." "$tmp/disk/.rockbox-ipod6g/"
printf 'rocks\n' > "$tmp/disk/.rockbox-ipod6g/rocks/apps.txt"
printf 'keep\n' > "$tmp/mnt2/keep.txt"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out2" 2>&1 ||
    { cat "$tmp/out2"; fail "rbupdate --from-disk failed"; }
grep -q "@progress 30 Copying Rockbox files" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no copy progress line"; }
grep -q "restored ipod6g" "$tmp/out2" ||
    { cat "$tmp/out2"; fail "no restored ipod6g line"; }
[ -s "$tmp/mnt2/.rockbox-ipod6g/rockbox.ipod" ] || fail "--from-disk did not restore rockbox.ipod"
[ -s "$tmp/mnt2/.rockbox-ipod6g/rocks/apps.txt" ] || fail "--from-disk did not restore subfolders"
[ "$(cat "$tmp/mnt2/keep.txt")" = keep ] || fail "--from-disk changed another card file"
[ -z "$(find "$tmp/mnt2" -maxdepth 1 -name '.rbcopy-*' -print)" ] || fail "temporary copy left on card"
IRIDIUM_RB_DIR="$tmp/rb" IRIDIUM_RB_MOUNT="$tmp/mnt2" \
IRIDIUM_RB_SOURCE="$tmp/disk/.rockbox-ipod6g" IRIDIUM_FETCH=/bin/false \
sh "$here/../iridium-rbupdate" ipod6g --from-disk > "$tmp/out3" 2>&1 &&
    fail "--from-disk overwrote an existing folder"
grep -q "already on the vPod drive" "$tmp/out3" ||
    { cat "$tmp/out3"; fail "no already-present error"; }
echo "rbupdate ipod6g tests passed"
