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
phase="$tmp/run/usb-guest-phase"
progress="$tmp/run/usb-guest-progress"
power="$tmp/run/power.json"
pref="$tmp/usb-linux-disk"

run() {
    PODIUM_MODE=ipod PODIUM_CONFIG_ROOT="$tmp/config" \
    PODIUM_USB_CABLE_ASK="$ask" PODIUM_USB_CABLE_ANSWER="$answer" \
    PODIUM_USB_CABLE_SHOWN="$shown" PODIUM_USB_PREF_FILE="$pref" \
    PODIUM_USB_GUEST_PHASE="$phase" PODIUM_USB_GUEST_PROGRESS="$progress" \
    PODIUM_POWER_JSON="$power" \
    PODIUM_MIC_WATCH_DISABLE=1 "$ctl" "$@"
}

state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t0\npref\tguest\nanswer\t\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
    fail "initial state is wrong: $state"
pass "initial state: no ask, Default preferred, no answer"

mkdir -p "${ask%/*}"
: > "$ask"
: > "$pref"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\t\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
    fail "pending Alternative state is wrong: $state"
pass "Alternative preferred with a pending ask"

[ "$(run usb-cable-answer shown)" = ok ] || fail "shown was not accepted"
[ -f "$shown" ] || fail "shown did not create its marker"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\t\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
    fail "shown changed the answer: $state"
pass "shown marks the dialog without answering"

[ "$(run usb-cable-answer charge)" = ok ] || fail "charge was not accepted"
[ "$(cat "$answer")" = charge ] || fail "charge answer file is wrong"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tcharge\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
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
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tsync\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
    fail "sync state is wrong: $state"
pass "sync answer replaces charge cleanly"

mkdir -p "${phase%/*}"
printf 'syncing' > "$phase"
printf '42' > "$progress"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tsync\nphase\tsyncing\nprogress\t42\nbattery\t-1')" ] ||
    fail "phase/progress state is wrong: $state"
pass "guest phase and progress are read"

printf 'bogus' > "$phase"
printf '999' > "$progress"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t1\npref\tlinux\nanswer\tsync\nphase\tidle\nprogress\t100\nbattery\t-1')" ] ||
    fail "phase/progress clamping is wrong: $state"
printf 'junk' > "$progress"
state=$(run usb-cable-state)
case "$state" in *"progress	0"*) ;; *) fail "bad progress did not reset to 0: $state";; esac
pass "bad phase and progress are normalised"

mkdir -p "${power%/*}"
printf '{"battery":{"percent":42,"status":"Discharging"}}' > "$power"
state=$(run usb-cable-state)
printf '%s\n' "$state" | grep -qx "$(printf 'battery\t42')" ||
    fail "battery percent is wrong: $state"
printf '{"battery":{"percent":150}}' > "$power"
state=$(run usb-cable-state)
printf '%s\n' "$state" | grep -qx "$(printf 'battery\t100')" ||
    fail "battery percent was not clamped: $state"
printf 'junk' > "$power"
state=$(run usb-cable-state)
printf '%s\n' "$state" | grep -qx "$(printf 'battery\t-1')" ||
    fail "a bad battery file did not read as unknown: $state"
rm -f "$power"
pass "battery percent from power.json is read, clamped and reset"

[ "$(run usb-cable-answer connect)" = ok ] || fail "connect was not accepted"
[ "$(cat "$answer")" = sync ] || fail "connect did not map to sync"
pass "connect is accepted as sync"

rm -f "$ask" "$answer" "$shown" "$pref" "$phase" "$progress"
state=$(run usb-cable-state)
[ "$state" = "$(printf 'ask\t0\npref\tguest\nanswer\t\nphase\tidle\nprogress\t0\nbattery\t-1')" ] ||
    fail "cleared state is wrong: $state"
pass "cable out clears everything"

echo "test-usb-cable-ask: ok"
