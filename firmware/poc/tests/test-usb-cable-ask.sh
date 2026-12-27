#!/bin/sh
# test-usb-cable-ask: the two USB cable prompt verbs of podium-radio-ctl.
#
# The RepriseOS usb-sync-charge extension and the Rockbox USB Connect plugin
# read the ask/pref state with usb-cable-state (bridge op 49) and send shown,
# charge or sync with usb-cable-answer (bridge op 50). This stays entirely in
# a temporary state tree. Usage: sh firmware/poc/tests/test-usb-cable-ask.sh
set -eu

here=$(cd "$(dirname "$0")" && pwd)
poc="$here/.."
ctl="$poc/podium-radio-ctl"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT

fail() { echo "FAIL: $*" >&2; exit 1; }
pass() { echo "PASS: $*"; }

sh -n "$ctl" || fail "podium-radio-ctl has a syntax error"

ask="$tmp/run/usb-cable-ask"
answer="$tmp/run/usb-cable-answer"
shown="$tmp/run/usb-cable-shown"
pref="$tmp/usb-linux-disk"

run() {
    PODIUM_MODE=ipod PODIUM_CONFIG_ROOT="$tmp/config" \
    PODIUM_USB_CABLE_ASK="$ask" PODIUM_USB_CABLE_ANSWER="$answer" \
    PODIUM_USB_CABLE_SHOWN="$shown" PODIUM_USB_PREF_FILE="$pref" \
    PODIUM_MIC_WATCH_DISABLE=1 "$ctl" "$@"
}

state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t0\npref\tguest\nanswer\t')" ] ||
    fail "initial state is wrong: $state"
pass "initial state: no ask, Default preferred, no answer"

mkdir -p "${ask%/*}"
: > "$ask"
: > "$pref"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\t')" ] ||
    fail "pending Alternative state is wrong: $state"
pass "Alternative preferred with a pending ask"

[ "$(run usb-cable-answer shown)" = ok ] || fail "shown was not accepted"
[ -f "$shown" ] || fail "shown did not create its marker"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\t')" ] ||
    fail "shown changed the answer: $state"
pass "shown marks the dialog without answering"

[ "$(run usb-cable-answer charge)" = ok ] || fail "charge was not accepted"
[ "$(cat "$answer")" = charge ] || fail "charge answer file is wrong"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tcharge')" ] ||
    fail "charge state is wrong: $state"
pass "charge answer is readable by the host"

if run usb-cable-answer bogus >"$tmp/out" 2>&1; then
    fail "a bad answer was accepted"
fi
grep -q '^error' "$tmp/out" || fail "a bad answer gave no error line"
[ "$(cat "$answer")" = charge ] || fail "a bad answer changed the file"
pass "a bad answer is refused"

[ "$(run usb-cable-answer sync)" = ok ] || fail "sync was not accepted"
[ "$(cat "$answer")" = sync ] || fail "sync answer file is wrong"
[ -z "$(ls "${answer}".new.* 2>/dev/null || :)" ] || fail "a temp answer file was left"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tsync')" ] ||
    fail "sync state is wrong: $state"
pass "sync answer replaces charge cleanly"

rm -f "$ask" "$answer" "$shown" "$pref"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t0\npref\tguest\nanswer\t')" ] ||
    fail "cleared state is wrong: $state"
pass "cable out clears everything"

echo "test-usb-cable-ask: ok"
