#!/bin/sh
# test-rbupdate-ipod6g: iridium-rbupdate ipod6g writes rb/ipod6g/rockbox.bin
# and .rockbox-ipod6g on the drive from a zip archive.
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
echo "rbupdate ipod6g tests passed"
