#!/bin/sh
# Self-test for vpod-y2reborn-input: every docs/PLATFORMS.md key byte, the
# CLASSIC-WHEEL ring zones (@xx at 30 half-pad positions a turn, 15 pads),
# lift, the Iridium chords, keyboard navigation, --stdin/--out/--chord.
# No Y2 hardware is involved; the Y2Reborn SDK input bridge speaks the same
# line protocol on a real device.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
hex() { od -An -tx1 | tr -s ' \n' ' ' | sed 's/^ //;s/ $//'; }

sh -n "$here/vpod-y2reborn-input"

# 1. PLATFORMS.md "Input bytes" table, row by row.
check() {
    got=$(printf '%s\n' "$2" | sh "$here/vpod-y2reborn-input" 2>/dev/null | hex)
    [ "$got" = "$3" ] || fail "$1: expected [$3], got [$got]"
}
check "wheel down -> e"     "wheel down"    "65"
check "wheel up -> q"       "wheel up"      "71"
check "page up -> q"        "pageup"        "71"
check "page down -> e"      "pagedown"      "65"
check "select press"        "select down"   "0a"
check "select release"      "select up"     "00"
check "menu press"          "menu down"     "4d"
check "menu release"        "menu up"       "6d"
check "prev/left press"     "left down"     "42"
check "prev/left release"   "left up"       "62"
check "next/right press"    "right down"    "46"
check "next/right release"  "right up"      "66"
check "play press"          "play down"     "50"
check "play release"        "play up"       "70"
check "vol up press"        "vol up down"   "56"
check "vol up release"      "vol up up"     "76"
check "vol down press"      "vol down down" "4e"
check "vol down release"    "vol down up"   "6e"
check "hold on"             "hold on"       "4c"
check "hold off"            "hold off"      "55"
check "hold toggle"         "hold toggle"   "48"
check "lift -> &"           "lift"          "26"
echo "PASS: PLATFORMS.md input-byte table"

# 2. CLASSIC-WHEEL ring zones: 15 pads, half a pad a position = 30 a turn,
#    120 ring positions (0..119) sent as @ + two hex digits. Top is 0,
#    right 30 (0x1e), bottom 60 (0x3c), left 90 (0x5a).
pos_hex() { printf '@%02x' "$1"; }
for n in 0 1 15 30 45 60 90 119; do
    got=$(printf 'touch %s\n' "$n" | sh "$here/vpod-y2reborn-input" | hex)
    want=$(printf '%s' "$(pos_hex "$n")" | hex)
    [ "$got" = "$want" ] || fail "touch $n: expected [$want], got [$got]"
done
got=$(printf 'touch 30\ntouch 60\nlift\n' | sh "$here/vpod-y2reborn-input" | hex)
[ "$got" = "40 31 65 40 33 63 26" ] || fail "zone sweep: got [$got]"
if printf 'touch 120\n' | sh "$here/vpod-y2reborn-input" >/dev/null 2>&1; then
    fail "touch 120 must be refused (ring is 0..119)"
fi
if printf 'touch fifty\n' | sh "$here/vpod-y2reborn-input" >/dev/null 2>&1; then
    fail "non-numeric touch must be refused"
fi
# A full turn of half-pad steps covers exactly the 30 zones (0..116 step 4).
ztmp="$tmp/zones.bin"
seq 0 4 116 | while read -r n; do printf 'touch %s\n' "$n"; done | \
    sh "$here/vpod-y2reborn-input" --out "$ztmp"
[ "$(tr -cd '@' <"$ztmp" | wc -c | tr -d ' ')" -eq 30 ] ||
    fail "half-pad sweep did not emit 30 @xx positions"
echo "PASS: CLASSIC-WHEEL ring zones (@xx, top/right/bottom/left, lift)"

# 3. Chords: Menu+Play/Pause and Menu+Select open the Quick Menu (both Y1/Y2
#    and Reborn contract); Left+Right+Play/Pause toggles upscale. The guest
#    sees the presses, then the releases, and the panel is told once.
chord_out="$tmp/chord.log"
printf 'menu down\nplay down\nplay up\nmenu up\n' | \
    sh "$here/vpod-y2reborn-input" --chord "$chord_out" >"$tmp/out.bin"
got=$(hex <"$tmp/out.bin")
[ "$got" = "4d 50 6d 00 62 66 70" ] || fail "menu+play chord bytes: [$got]"
grep -qx 'quick-menu' "$chord_out" || fail "menu+play chord did not notify quick-menu"
[ "$(wc -l <"$chord_out" | tr -d ' ')" -eq 1 ] || fail "menu+play chord notified more than once"

: >"$chord_out"
printf 'menu down\nselect down\nselect up\nmenu up\n' | \
    sh "$here/vpod-y2reborn-input" --chord "$chord_out" >"$tmp/out.bin"
got=$(hex <"$tmp/out.bin")
[ "$got" = "4d 0a 6d 00 62 66 70" ] || fail "menu+select chord bytes: [$got]"
grep -qx 'quick-menu' "$chord_out" || fail "menu+select chord did not notify quick-menu"

: >"$chord_out"
printf 'left down\nright down\nplay down\nleft up\nright up\nplay up\n' | \
    sh "$here/vpod-y2reborn-input" --chord "$chord_out" >"$tmp/out.bin"
got=$(hex <"$tmp/out.bin")
[ "$got" = "42 46 50 6d 00 62 66 70" ] || fail "upscale chord bytes: [$got]"
grep -qx 'upscale' "$chord_out" || fail "left+right+play did not notify upscale"

# A plain Menu press on its own is still a normal Menu press and release.
got=$(printf 'menu down\nmenu up\n' | sh "$here/vpod-y2reborn-input" --chord "$chord_out" | hex)
[ "$got" = "4d 6d" ] || fail "plain menu: [$got]"
echo "PASS: Quick Menu and upscale chords"

# 4. Keyboard navigation: W/A/S/D, arrows, Enter, Space, Backspace, Escape, H.
check "key W"       "key W"       "71"
check "key S"       "key S"       "65"
check "key Up"      "key Up"      "71"
check "key Down"    "key Down"    "65"
check "key A"       "key A"       "42 62"
check "key D"       "key D"       "46 66"
check "key Left"    "key Left"    "42 62"
check "key Right"   "key Right"   "46 66"
check "key Enter"   "key Enter"   "0a 00"
check "key Space"   "key Space"   "0a 00"
check "key Backsp"  "key Backspace" "4d 6d"
check "key Escape"  "key Escape"  "4d 6d"
check "key H"       "key H"       "48"
echo "PASS: keyboard navigation bytes"

# 5. --out writes the same bytes to a file (the runner's input pipe), and an
#    unknown event fails loudly instead of silently dropping input.
printf 'wheel up\nwheel down\n' | sh "$here/vpod-y2reborn-input" --out "$tmp/keys.bin"
[ "$(hex <"$tmp/keys.bin")" = "71 65" ] || fail "--out bytes mismatch"
if printf 'wiggle left\n' | sh "$here/vpod-y2reborn-input" >/dev/null 2>&1; then
    fail "unknown event must fail"
fi
# --stdin is accepted explicitly (the SDK bridge's default channel).
got=$(printf 'wheel down\n' | sh "$here/vpod-y2reborn-input" --stdin | hex)
[ "$got" = "65" ] || fail "--stdin mode mismatch"
echo "PASS: --stdin/--out and unknown-event failure"

echo "test-y2reborn-wheel: ok"
