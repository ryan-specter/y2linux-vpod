#!/bin/sh
# test-usbd-guest-ask: Alternative USB mode asks a running guest Charge or
# Sync inside its own screen instead of stopping it at once.
#
# Why: with Alternative preferred, a computer on the cable used to stop the
# guest immediately and export Linux's disk. The RepriseOS usb-sync-charge
# extension and the Rockbox USB Connect plugin poll /run/podium/usb-cable-ask
# (host operations 49 and 50), mark /run/podium/usb-cable-shown while their
# prompt is up, and write the answer. A guest without a screen for the prompt
# must still fall back to disk mode after a short grace, so this is safe on
# every guest and on a normal boot.
#
# The daemon's marked cable-ask helpers are run here against a fixture tree;
# the main loop wiring is checked in the script text.
set -eu

here=$(cd "$(dirname "$0")" && pwd)
src=$here/../podium-usbd
tmp=$(mktemp -d)
trap 'rm -rf "${tmp:?}"' EXIT
fail() { echo "FAIL: $*" >&2; exit 1; }

sh -n "$src" || fail "podium-usbd has a syntax error"

sed -n '/^# >>> cable-ask/,/^# <<< cable-ask/p' "$src" > "$tmp/ask.sh"
[ -s "$tmp/ask.sh" ] || fail "the cable-ask helpers are not marked in podium-usbd"
grep -q '^cable_ask_action()' "$tmp/ask.sh" || fail "cable_ask_action is missing"
grep -q '^guest_can_ask()' "$tmp/ask.sh" || fail "guest_can_ask is missing"
grep -q '^cable_ask_begin()' "$tmp/ask.sh" || fail "cable_ask_begin is missing"

# ---- the main-loop wiring ---------------------------------------------------
# The Alternative-mode plug branch must ask a guest that can show the prompt,
# not enter disk mode directly; entering disk mode waits for the Sync/Connect
# answer (or the grace fallback).
awk '/if \[ "\$present" = computer \] && usb_host_attached &&/,/^        fi$/' "$src" \
    > "$tmp/alt-branch.sh"
grep -q 'guest_can_ask' "$tmp/alt-branch.sh" ||
    fail "Alternative plug-in does not ask the guest"
grep -q 'cable_ask_begin' "$tmp/alt-branch.sh" ||
    fail "Alternative plug-in does not open the question"
grep -q 'asking the guest Charge or Sync' "$tmp/alt-branch.sh" ||
    fail "the guest question is not logged"
grep -q 'cable_ask_action' "$src" || fail "the pending question is never resolved"
grep -q 'Sync from the guest; entering disk mode' "$src" ||
    fail "a guest Sync answer does not enter disk mode"
grep -q 'Charge from the guest; the guest keeps running' "$src" ||
    fail "a guest Charge answer does not keep the guest running"
grep -q 'the guest did not show Charge or Sync; entering disk mode' "$src" ||
    fail "the missing-guest-screen fallback is missing"
grep -q 'if \[ -e "\$CABLE_ASK" \] && guest_running; then' "$src" ||
    fail "the pending question is not limited to a running guest"
grep -q 'wait_unplug=1; bound_seen=0; out_polls=0' "$src" ||
    fail "Charge does not hold off disk mode until the cable is out"
grep -q 'podium-usb charge on' "$src" ||
    fail "Charge does not make the port charge-only"
grep -q 'guest_charge_only' "$src" ||
    fail "Charge-only is not released on cable-out or guest change"
grep -q '\[ "\${guest_charge_only:-0}" = 0 \]' "$src" ||
    fail "the generic present-change path undoes a guest Charge"
# The selector's own question (no guest) still works as before.
grep -q 'USB cable: Sync; entering disk mode' "$src" ||
    fail "the selector Sync path changed"

# ---- the helpers against a fixture tree ------------------------------------
export MODE_FILE="$tmp/mode"
export CABLE_ASK="$tmp/ask"
export CABLE_ANSWER="$tmp/answer"
export CABLE_SHOWN="$tmp/shown"
cable_ask_since=0
cable_action=none
log() { echo "$*" >> "$tmp/log"; }
# shellcheck disable=SC1090
. "$tmp/ask.sh"
FAKE_NOW=1000
cable_now() { echo "$FAKE_NOW"; }

for m in reprise rockbox rockbox:ipod6g; do
    printf '%s\n' "$m" > "$MODE_FILE"
    guest_can_ask || fail "$m cannot ask the guest"
done
for m in ipod classic linux desktop ""; do
    printf '%s\n' "$m" > "$MODE_FILE"
    guest_can_ask && fail "$m must go straight to disk mode"
done

printf 'reprise\n' > "$MODE_FILE"
FAKE_NOW=1000
: > "$tmp/answer"
: > "$tmp/shown"
cable_ask_begin || fail "cable_ask_begin failed"
[ -e "$CABLE_ASK" ] || fail "the question file was not created"
[ ! -e "$CABLE_ANSWER" ] || fail "a stale answer survived a new question"
[ ! -e "$CABLE_SHOWN" ] || fail "a stale shown marker survived a new question"
[ "$cable_ask_since" = 1000 ] || fail "the question start time was not recorded (got '$cable_ask_since')"

FAKE_NOW=1001
cable_ask_action
[ "$cable_action" = wait ] || fail "a new question must wait for the guest"
FAKE_NOW=1004
cable_ask_action
[ "$cable_action" = wait ] || fail "the grace time ended too early"
FAKE_NOW=1005
cable_ask_action
[ "$cable_action" = fallback ] || fail "no guest screen must fall back after the grace"
[ "$(cat "$MODE_FILE")" = reprise ] || fail "the fixture mode was lost"

# While the guest reports its prompt on screen the host waits for an answer,
# however long the owner takes.
: > "$CABLE_SHOWN"
FAKE_NOW=9999
cable_ask_action
[ "$cable_action" = wait ] || fail "a shown prompt must not fall back"
FAKE_NOW=10000
cable_ask_action
[ "$cable_action" = wait ] || fail "a shown prompt timed out"

# Answers beat the shown marker; an unknown word is not an answer.
printf 'sync\n' > "$CABLE_ANSWER"
cable_ask_action
[ "$cable_action" = sync ] || fail "sync was not read as Sync"
printf 'charge \r\n' > "$CABLE_ANSWER"
cable_ask_action
[ "$cable_action" = charge ] || fail "charge was not read as Charge"
printf 'connect\n' > "$CABLE_ANSWER"
cable_ask_action
[ "$cable_action" = sync ] || fail "connect was not read as Sync"
printf 'nonsense\n' > "$CABLE_ANSWER"
FAKE_NOW=20000
cable_ask_action
[ "$cable_action" = wait ] || fail "an unknown answer must not stop the host"
rm -f "$CABLE_SHOWN"
cable_ask_action
[ "$cable_action" = fallback ] || fail "an unknown answer must fall back after the grace"

cable_clean
[ ! -e "$CABLE_ASK" ] && [ ! -e "$CABLE_ANSWER" ] && [ ! -e "$CABLE_SHOWN" ] ||
    fail "cable_clean left a question file behind"
[ "$cable_ask_since" = 0 ] || fail "cable_clean kept the question start time"
cable_ask_action
[ "$cable_action" = none ] || fail "no question file must read as none"

# A question inherited with no recorded start time gets a fresh grace.
FAKE_NOW=5000
: > "$CABLE_ASK"
rm -f "$CABLE_ANSWER" "$CABLE_SHOWN"
cable_ask_since=0
cable_ask_action
[ "$cable_action" = wait ] || fail "an inherited question did not start its grace"
FAKE_NOW=5005
cable_ask_action
[ "$cable_action" = fallback ] || fail "an inherited question never fell back"
cable_clean

echo "test-usbd-guest-ask: ok"
