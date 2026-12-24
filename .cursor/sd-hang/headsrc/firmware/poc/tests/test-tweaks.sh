#!/bin/sh
# test-tweaks - exercise the local tweak store without a player.
#
# Checks install/list/disable/enable/toggle/remove, the composed active file,
# malformed patch rejection, guest-firmware pinning and the no-tweaks fallback.
# It uses a temporary state directory and never touches /data/podium.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tool=$here/../iridium-tweaks
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT HUP INT TERM

export IRIDIUM_TWEAK_STATE=$tmp/state
export IRIDIUM_BASE_PATCHES=$tmp/osos.patches
export IRIDIUM_ACTIVE_PATCHES=$tmp/osos.tweaks.patches
export IRIDIUM_GUEST_OSOS=$tmp/osos.bin

fail() { echo "test-tweaks: FAIL: $*" >&2; exit 1; }
pass() { echo "test-tweaks: $*"; }

[ -x "$tool" ] || fail "$tool is not executable"
mkdir -p "$tmp/state/enabled"
printf '%s\n' '# stock hooks' '00100000 11111111 22222222' > "$IRIDIUM_BASE_PATCHES"
printf 'guest firmware\n' > "$IRIDIUM_GUEST_OSOS"
guest_sum=$(sha256sum "$IRIDIUM_GUEST_OSOS" | awk '{print $1}')

mkdir "$tmp/one"
cat > "$tmp/one/manifest" <<EOF
id=one
name=One Tweak
version=1.0
guest_sha256=$guest_sum
EOF
printf '%s\n' '# change a word' '00100004 33333333 44444444' > "$tmp/one/patches.txt"

sh "$tool" install "$tmp/one" > "$tmp/install.log" ||
    fail "install failed: $(cat "$tmp/install.log")"
grep -q 'installed one' "$tmp/install.log" || fail "install did not report the package"
[ -e "$IRIDIUM_TWEAK_STATE/enabled/one" ] || fail "a new package is not enabled"
[ -f "$IRIDIUM_ACTIVE_PATCHES" ] || fail "install did not compose the active file"
grep -q '00100000 11111111 22222222' "$IRIDIUM_ACTIVE_PATCHES" ||
    fail "the stock patch is missing from the composed file"
grep -q '00100004 33333333 44444444' "$IRIDIUM_ACTIVE_PATCHES" ||
    fail "the tweak patch is missing from the composed file"
sh "$tool" list --tsv | grep -q "one	One Tweak	1.0	on" ||
    fail "list --tsv did not report the installed package"

sh "$tool" disable one > /dev/null || fail "disable failed"
[ ! -e "$IRIDIUM_TWEAK_STATE/enabled/one" ] || fail "disable left the marker"
[ ! -e "$IRIDIUM_ACTIVE_PATCHES" ] || fail "disable left the composed file"
sh "$tool" enable one > /dev/null || fail "enable failed"
[ -f "$IRIDIUM_ACTIVE_PATCHES" ] || fail "enable did not compose the active file"
sh "$tool" toggle one > /dev/null || fail "toggle failed"
[ ! -e "$IRIDIUM_TWEAK_STATE/enabled/one" ] || fail "toggle did not disable"
sh "$tool" toggle one > /dev/null || fail "toggle back failed"
sh "$tool" status | grep -q 'enabled:   1' || fail "status did not count the enabled tweak"
sh "$tool" verify > /dev/null || fail "verify rejected a valid package"

mkdir "$tmp/bad"
printf 'id=bad\nname=Bad\nversion=1\n' > "$tmp/bad/manifest"
printf '%s\n' '00100000 11111111' > "$tmp/bad/patches.txt"
if sh "$tool" install "$tmp/bad" > "$tmp/bad.log" 2>&1; then
    fail "a short patch line was accepted"
fi
grep -q 'fewer than three' "$tmp/bad.log" || fail "bad patch had no useful diagnostic"

mkdir "$tmp/other"
cat > "$tmp/other/manifest" <<EOF
id=other
name=Other
version=2
guest_sha256=0000000000000000000000000000000000000000000000000000000000000000
EOF
printf '%s\n' '00100008 55555555 66666666' > "$tmp/other/patches.txt"
if sh "$tool" install "$tmp/other" > "$tmp/other.log" 2>&1; then
    fail "a package for another firmware was accepted"
fi
grep -q 'different iPod firmware' "$tmp/other.log" || fail "firmware mismatch had no diagnostic"

sh "$tool" remove one > /dev/null || fail "remove failed"
[ ! -d "$IRIDIUM_TWEAK_STATE/one" ] || fail "remove left the package"
[ ! -e "$IRIDIUM_TWEAK_STATE/enabled/one" ] || fail "remove left the marker"
[ ! -e "$IRIDIUM_ACTIVE_PATCHES" ] || fail "remove left the composed file"

pass "ok"
